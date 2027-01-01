#include "video.hpp"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <wrl/client.h>
#include <memory>
#include <vector>

#if defined(__MINGW32__)
// Older MinGW headers omit this Windows 8+ function.
extern "C" HRESULT WINAPI D2D1CreateDevice(IDXGIDevice*, const D2D1_CREATION_PROPERTIES*, ID2D1Device**);
#endif

namespace {
using Microsoft::WRL::ComPtr;

struct Fit {
    int w, h, x, y;
    Fit(int srcW, int srcH, int dstW, int dstH) {
        w = dstW; h = MulDiv(srcH, dstW, srcW);
        if (h > dstH) { h = dstH; w = MulDiv(srcW, dstH, srcH); }
        if (h < 1) h = 1;
        if (w < 1) w = 1;
        x = (dstW - w)/2; y = (dstH - h)/2;
    }
    D2D1_RECT_F rect() const {
        return {float(x), float(y), float(x+w), float(y+h)};
    }
};

void paintPointer(HDC dest, const RECT& rect, const Fit& fit);

// After a flip chain is associated with LIVE, Windows ignores GDI drawing
// to that HWND. If desktop duplication is interrupted, read the same source
// into a top-down memory bitmap and keep presenting with the original chain.
struct DesktopDib {
    HDC memory = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    void* pixels = nullptr;

    ~DesktopDib() {
        if (previous) SelectObject(memory,previous);
        if (bitmap) DeleteObject(bitmap);
        if (memory) DeleteDC(memory);
    }

    bool read(const RECT& source) {
        const int sw = source.right-source.left, sh = source.bottom-source.top;
        HDC screen = GetDC(nullptr);
        if (!screen) return false;
        if (!memory) {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = sw;
            info.bmiHeader.biHeight = -sh;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            memory = CreateCompatibleDC(screen);
            bitmap = CreateDIBSection(screen,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
            if (memory && bitmap) previous = SelectObject(memory,bitmap);
        }
        bool ok = previous && pixels &&
            BitBlt(memory,0,0,sw,sh,screen,source.left,source.top,SRCCOPY|CAPTUREBLT);
        ReleaseDC(nullptr,screen);
        if (!ok) return false;
        paintPointer(memory,source,Fit(sw,sh,sw,sh));
        return GdiFlush() != FALSE;
    }
};

struct Gpu {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> source;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<IDXGIOutput1> output;
    HMONITOR selectedMonitor = nullptr;
    ComPtr<ID2D1Device> d2d;
    ComPtr<ID2D1DeviceContext> draw;
    ComPtr<ID3D11Texture2D> copy;
    ComPtr<ID2D1Bitmap1> desktop, pointer;
    D2D1_SIZE_U pointerSize{};
    DXGI_OUTDUPL_POINTER_POSITION pos{};
    UINT cw = 0, ch = 0;
    bool valid = false;
    ULONGLONG started = 0;
    ULONGLONG retryAt = 0;
    std::unique_ptr<DesktopDib> dib;

    static bool findOutput(IDXGIFactory1* factory, HMONITOR mon,
                           IDXGIAdapter1** selected, IDXGIOutput1** out) {
        for (UINT i = 0; ; ++i) {
            ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(i, adapter.GetAddressOf()))) return false;
            for (UINT j = 0; ; ++j) {
                ComPtr<IDXGIOutput> o;
                if (FAILED(adapter->EnumOutputs(j, o.GetAddressOf()))) break;
                DXGI_OUTPUT_DESC d{};
                if (FAILED(o->GetDesc(&d)) || !d.AttachedToDesktop || d.Monitor != mon) continue;
                // Rotated desktops are handled by GDI in native orientation.
                if (d.Rotation != DXGI_MODE_ROTATION_IDENTITY ||
                    FAILED(o->QueryInterface(IID_PPV_ARGS(out)))) return false;
                *selected = adapter.Detach();
                return true;
            }
        }
    }

    bool duplicate(UINT w, UINT h) {
        DXGI_OUTPUT_DESC d{};
        if (FAILED(output->GetDesc(&d)) || !d.AttachedToDesktop ||
            d.Monitor != selectedMonitor || d.Rotation != DXGI_MODE_ROTATION_IDENTITY)
            return false;
        ComPtr<IDXGIOutputDuplication> next;
        if (FAILED(output->DuplicateOutput(device.Get(), next.GetAddressOf()))) return false;
        DXGI_OUTDUPL_DESC info{};
        next->GetDesc(&info);
        if (info.ModeDesc.Width != w || info.ModeDesc.Height != h) return false;
        source.Attach(next.Detach());
        valid = false;
        started = GetTickCount64();
        return true;
    }

    bool init(HWND dest, HMONITOR mon, UINT w, UINT h) {
        selectedMonitor = mon;
        ComPtr<IDXGIFactory2> factory;
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))) ||
            !findOutput(factory.Get(), mon, adapter.GetAddressOf(), output.GetAddressOf())) return false;
        if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                    D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                    device.GetAddressOf(), nullptr, context.GetAddressOf()))) return false;
        if (!duplicate(w,h)) return false;

        ComPtr<IDXGIDevice> dx;
        if (FAILED(device.As(&dx)) ||
            FAILED(D2D1CreateDevice(dx.Get(), nullptr, d2d.GetAddressOf())) ||
            FAILED(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, draw.GetAddressOf()))) return false;
        draw->SetDpi(96,96);

        // A persistent shader-readable copy keeps the duplication frame lifetime
        // short and allows repainting an unchanged desktop after a window resize.
        D3D11_TEXTURE2D_DESC t{};
        t.Width = w; t.Height = h; t.MipLevels = t.ArraySize = t.SampleDesc.Count = 1;
        t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ComPtr<IDXGISurface> surface;
        D2D1_BITMAP_PROPERTIES1 p{{t.Format, D2D1_ALPHA_MODE_IGNORE},96,96,D2D1_BITMAP_OPTIONS_NONE,nullptr};
        if (FAILED(device->CreateTexture2D(&t, nullptr, copy.GetAddressOf())) ||
            FAILED(copy.As(&surface)) ||
            FAILED(draw->CreateBitmapFromDxgiSurface(surface.Get(), &p, desktop.GetAddressOf()))) return false;

        // A windowed flip chain keeps updating even when other windows cover
        // LIVE. Full-frame redraw on every tick permits FLIP_DISCARD.
        // This is the last fallible step before committing to GPU presentation.
        DXGI_SWAP_CHAIN_DESC1 sc{};
        sc.Format = t.Format;
        sc.SampleDesc.Count = 1; sc.BufferCount = 2;
        sc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sc.Scaling = DXGI_SCALING_STRETCH;
        sc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        sc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        if (FAILED(factory->CreateSwapChainForHwnd(device.Get(),dest,&sc,nullptr,nullptr,
                swap.GetAddressOf()))) return false;
        factory->MakeWindowAssociation(dest, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        return true;
    }

    bool resize(UINT w, UINT h) {
        if (cw == w && ch == h) return true;
        draw->SetTarget(nullptr);
        context->ClearState();
        context->Flush();
        ComPtr<IDXGISurface> back;
        ComPtr<ID2D1Bitmap1> target;
        D2D1_BITMAP_PROPERTIES1 p{{DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE},96,96,
            D2D1_BITMAP_OPTIONS(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW),nullptr};
        if (FAILED(swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0)) ||
            FAILED(swap->GetBuffer(0, IID_PPV_ARGS(back.GetAddressOf()))) ||
            FAILED(draw->CreateBitmapFromDxgiSurface(back.Get(), &p, target.GetAddressOf()))) return false;
        draw->SetTarget(target.Get());
        cw = w; ch = h;
        return true;
    }

    void updatePointer(UINT bytes) {
        pointer.Reset();
        if (bytes > 4*1024*1024) return;
        std::vector<BYTE> data(bytes);
        UINT written = 0;
        DXGI_OUTDUPL_POINTER_SHAPE_INFO shape{};
        if (FAILED(source->GetFramePointerShape(bytes, data.data(), &written, &shape))) return;
        bool mono = shape.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME;
        UINT w = shape.Width, h = mono ? shape.Height/2 : shape.Height;
        if (!w || !h || w > 1024 || h > 1024 || shape.Pitch < (mono ? (w+7)/8 : w*4) ||
            UINT64(shape.Pitch)*shape.Height > bytes) return;
        std::vector<DWORD> rgba(w*h);
        for (UINT y = 0; y < h; ++y) {
            const BYTE* row = data.data() + y*shape.Pitch;
            for (UINT x = 0; x < w; ++x) {
                DWORD& out = rgba[y*w+x];
                if (mono) {
                    const BYTE mask = BYTE(0x80 >> (x%8));
                    bool a = (row[x/8] & mask) != 0;
                    bool b = (row[h*shape.Pitch+x/8] & mask) != 0;
                    // Inverse pixels are approximated as white.
                    out = b ? 0xFFFFFFFFu : a ? 0 : 0xFF000000u;
                } else {
                    const BYTE* c = row + x*4;
                    if (shape.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR)
                        out = c[3] && !(c[0]|c[1]|c[2]) ? 0 : 0xFF000000u|(c[2]<<16)|(c[1]<<8)|c[0];
                    else {
                        DWORD a = c[3];
                        out = (a<<24) | ((a*c[2]/255)<<16) | ((a*c[1]/255)<<8) | (a*c[0]/255);
                    }
                }
            }
        }
        D2D1_BITMAP_PROPERTIES1 props{{DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED},
                                      96,96,D2D1_BITMAP_OPTIONS_NONE,nullptr};
        pointerSize = {w,h};
        draw->CreateBitmap(pointerSize, rgba.data(), w*4, &props, pointer.GetAddressOf());
    }

    bool capture() {
        DXGI_OUTDUPL_FRAME_INFO frame{};
        ComPtr<IDXGIResource> resource;
        HRESULT hr = source->AcquireNextFrame(0, &frame, resource.GetAddressOf());
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (!valid) return GetTickCount64() - started < 1500;
        } else {
            if (FAILED(hr)) return false;
            ComPtr<ID3D11Texture2D> tex;
            bool ok = SUCCEEDED(resource.As(&tex));
            if (ok && (!valid || frame.LastPresentTime.QuadPart)) {
                context->CopyResource(copy.Get(), tex.Get());
                valid = true;
            }
            if (frame.LastMouseUpdateTime.QuadPart) pos = frame.PointerPosition;
            if (frame.PointerShapeBufferSize) updatePointer(frame.PointerShapeBufferSize);
            if (FAILED(source->ReleaseFrame()) || !ok) return false;
        }
        return true;
    }

    bool render(UINT w, UINT h, const RECT& rect) {
        const int sw = rect.right-rect.left, sh = rect.bottom-rect.top;
        const auto now = GetTickCount64();
        if (!source && now >= retryAt) {
            retryAt = now + 3000;
            duplicate(sw,sh);
        }
        if (source && !capture()) {
            source.Reset();
            pointer.Reset();
            pos = {};
            valid = false;
            retryAt = now + 3000;
        }
        if (!valid) {
            if (!dib) dib.reset(new DesktopDib);
            if (!dib->read(rect)) return false;
            context->UpdateSubresource(copy.Get(),0,nullptr,dib->pixels,UINT(sw)*4,0);
        } else {
            dib.reset();
        }
        if (!resize(w,h)) return false;
        Fit fit(sw,sh,w,h);
        draw->BeginDraw();
        draw->Clear(D2D1_COLOR_F{0,0,0,1});
        draw->DrawBitmap(desktop.Get(), fit.rect());
        if (pos.Visible && pointer) {
            const float sx = float(fit.w)/sw, sy = float(fit.h)/sh;
            const float x = fit.x+sx*pos.Position.x, y = fit.y+sy*pos.Position.y;
            draw->PushAxisAlignedClip(fit.rect(),D2D1_ANTIALIAS_MODE_ALIASED);
            draw->DrawBitmap(pointer.Get(),
                D2D1_RECT_F{x,y,x+sx*pointerSize.width,y+sy*pointerSize.height});
            draw->PopAxisAlignedClip();
        }
        if (FAILED(draw->EndDraw())) return false;
        const HRESULT hr = swap->Present(1, DXGI_PRESENT_DO_NOT_WAIT);
        // Keep pumping frames on temporary backpressure and all success
        // statuses, including DXGI_STATUS_OCCLUDED if a driver reports it.
        return SUCCEEDED(hr) || hr == DXGI_ERROR_WAS_STILL_DRAWING;
    }
};

void paintPointer(HDC dest, const RECT& rect, const Fit& fit) {
    CURSORINFO ci{};
    ci.cbSize = sizeof ci;
    ICONINFO icon{};
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !PtInRect(&rect, ci.ptScreenPos)
            || !GetIconInfo(ci.hCursor, &icon)) return;
    BITMAP bm{};
    if (GetObjectW(icon.hbmColor ? icon.hbmColor : icon.hbmMask,sizeof bm,&bm)) {
        int sw = rect.right-rect.left, sh = rect.bottom-rect.top;
        int x = fit.x+MulDiv(ci.ptScreenPos.x-rect.left-int(icon.xHotspot),fit.w,sw);
        int y = fit.y+MulDiv(ci.ptScreenPos.y-rect.top-int(icon.yHotspot),fit.h,sh);
        DrawIconEx(dest,x,y,ci.hCursor,MulDiv(bm.bmWidth,fit.w,sw),
            MulDiv(icon.hbmColor ? bm.bmHeight : bm.bmHeight/2,fit.h,sh),0,nullptr,DI_NORMAL);
    }
    if (icon.hbmColor) DeleteObject(icon.hbmColor);
    if (icon.hbmMask) DeleteObject(icon.hbmMask);
}
} // namespace

struct Video::State {
    HWND dest{};
    HMONITOR mon{};
    MONITORINFOEXW initial{};
    int sw = 0, sh = 0;
    bool broken = false;
    std::unique_ptr<Gpu> gpu;

    bool matches() const {
        MONITORINFOEXW now{};
        now.cbSize = sizeof now;
        return GetMonitorInfoW(mon,&now) && EqualRect(&initial.rcMonitor,&now.rcMonitor)
            && !lstrcmpiW(initial.szDevice,now.szDevice);
    }

    bool gdi(int w, int h) const {
        HDC screen = GetDC(nullptr);
        HDC dc = GetDC(dest);
        bool ok = false;
        if (screen && dc) {
            Fit fit(sw,sh,w,h);
            const RECT& r = initial.rcMonitor;
            int saved = SaveDC(dc);
            if (fit.w != w || fit.h != h) {
                ExcludeClipRect(dc,fit.x,fit.y,fit.x+fit.w,fit.y+fit.h);
                PatBlt(dc,0,0,w,h,BLACKNESS);
                RestoreDC(dc,saved);
                saved = SaveDC(dc);
            }
            SetStretchBltMode(dc,COLORONCOLOR);
            ok = StretchBlt(dc,fit.x,fit.y,fit.w,fit.h,screen,r.left,r.top,sw,sh,SRCCOPY|CAPTUREBLT);
            if (ok) paintPointer(dc,r,fit);
            RestoreDC(dc,saved);
        }
        if (dc) ReleaseDC(dest,dc);
        if (screen) ReleaseDC(nullptr,screen);
        return ok;
    }
};

Video::Video() = default;
Video::~Video() { stop(); }

bool Video::start(HWND output, HMONITOR display) {
    stop();
    state = new State;
    state->mon = display;
    state->dest = output;
    state->initial.cbSize = sizeof state->initial;
    if (!IsWindow(output) || !GetMonitorInfoW(display,&state->initial)) {
        state->broken = true;
        return false;
    }
    const RECT& rc = state->initial.rcMonitor;
    state->sw = rc.right-rc.left;
    state->sh = rc.bottom-rc.top;
    if (state->sw <= 0 || state->sh <= 0) { state->broken = true; return false; }
    state->gpu.reset(new Gpu);
    if (!state->gpu->init(output,display,state->sw,state->sh)) state->gpu.reset();
    tick();
    return !failed();
}

void Video::tick() {
    if (!state || state->broken) return;
    auto& s = *state;
    RECT rect{};
    if (!s.matches() || !GetClientRect(s.dest,&rect)) { s.broken = true; return; }
    if (IsIconic(s.dest) || rect.right <= 0 || rect.bottom <= 0) return;
    // Choose the presentation API once per HWND. A device-loss error after
    // flip initialization requires stopping LIVE and creating a fresh HWND.
    if (s.gpu) s.broken = !s.gpu->render(rect.right,rect.bottom,s.initial.rcMonitor);
    else s.broken = !s.gdi(rect.right,rect.bottom);
}

void Video::stop() { delete state; state = nullptr; }
bool Video::failed() const { return state && state->broken; }
const wchar_t* Video::status() const {
    if (!state) return L"";
    if (state->broken) return L"Display unavailable";
    if (!state->gpu) return L"GDI";
    return state->gpu->dib ? L"GDI → DXGI" : L"DXGI";
}
