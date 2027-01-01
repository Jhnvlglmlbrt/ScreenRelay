#include "video.hpp"
#include "videoarea.hpp"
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

// A hotplug can make old desktop coordinates cover an unrelated monitor.
// Check the explicit handle, role, device and complete bounds. Never redirect
// a missing handle to a "nearest" display or the Windows primary display.
struct Screen {
    HMONITOR handle = nullptr;
    MONITORINFOEXW initial{};
    RECT area{};
    bool cursor = true, workOnly = false;

    int width() const { return area.right - area.left; }
    int height() const { return area.bottom - area.top; }

    bool matches() const {
        MONITORINFOEXW now{};
        now.cbSize = sizeof now;
        const RECT& r = initial.rcMonitor;
        return handle && GetMonitorInfoW(handle,&now) &&
            (now.dwFlags & MONITORINFOF_PRIMARY) == (initial.dwFlags & MONITORINFOF_PRIMARY) &&
            (!workOnly || EqualRect(&initial.rcWork,&now.rcWork)) &&
            EqualRect(&r,&now.rcMonitor) && !lstrcmpiW(initial.szDevice,now.szDevice) &&
            MonitorFromPoint({r.left,r.top},MONITOR_DEFAULTTONULL) == handle &&
            MonitorFromPoint({r.right-1,r.bottom-1},MONITOR_DEFAULTTONULL) == handle;
    }

    bool select(HMONITOR display, bool secondaryOnly, bool showCursor, bool hideTaskbar, RECT crop) {
        initial.cbSize = sizeof initial;
        if (!display || !GetMonitorInfoW(display,&initial) ||
            (secondaryOnly && (initial.dwFlags & MONITORINFOF_PRIMARY)) ||
            IsRectEmpty(&initial.rcMonitor)) return false;
        auto bounds = [](const RECT& r) -> videoarea::Rect { return {r.left,r.top,r.right,r.bottom}; };
        auto a = videoarea::select(bounds(initial.rcMonitor),bounds(initial.rcWork),hideTaskbar,bounds(crop));
        if (!a.valid()) return false;
        area = {a.left,a.top,a.right,a.bottom};
        cursor = showCursor;
        workOnly = hideTaskbar;
        handle = display;
        return matches();
    }
};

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

    bool read(const Screen& selected) {
        const RECT& source = selected.area;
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
        bool ok = previous && pixels && selected.matches() &&
            BitBlt(memory,0,0,sw,sh,screen,source.left,source.top,SRCCOPY|CAPTUREBLT);
        ReleaseDC(nullptr,screen);
        if (!ok) return false;
        if (selected.cursor) paintPointer(memory,source,Fit(sw,sh,sw,sh));
        // A reconfiguration between the check and BitBlt must not publish
        // even one frame. This memory bitmap is never itself a LIVE surface.
        return GdiFlush() != FALSE && selected.matches();
    }
};

struct Gpu {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> source;
    ComPtr<IDXGISwapChain1> swap;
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

    bool duplicate(const Screen& screen) {
        // Re-enumerate the output after unplug/replug. An old factory may
        // still describe the device layout from before the display change.
        ComPtr<IDXGIFactory1> factory;
        ComPtr<IDXGIAdapter1> adapter;
        ComPtr<IDXGIOutput1> output;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))) ||
            !findOutput(factory.Get(),screen.handle,adapter.GetAddressOf(),output.GetAddressOf()))
            return false;
        const RECT& rect = screen.initial.rcMonitor;
        DXGI_OUTPUT_DESC d{};
        if (FAILED(output->GetDesc(&d)) || !d.AttachedToDesktop ||
            d.Monitor != screen.handle || d.Rotation != DXGI_MODE_ROTATION_IDENTITY ||
            !EqualRect(&rect,&d.DesktopCoordinates) ||
            lstrcmpiW(d.DeviceName,screen.initial.szDevice) || !screen.matches())
            return false;
        ComPtr<IDXGIOutputDuplication> next;
        if (FAILED(output->DuplicateOutput(device.Get(), next.GetAddressOf()))) return false;
        DXGI_OUTDUPL_DESC info{};
        next->GetDesc(&info);
        if (info.ModeDesc.Width != UINT(rect.right-rect.left) ||
            info.ModeDesc.Height != UINT(rect.bottom-rect.top)) return false;
        source.Attach(next.Detach());
        valid = false;
        started = GetTickCount64();
        return true;
    }

    void detach() {
        source.Reset();
        pointer.Reset();
        desktop.Reset();
        copy.Reset();
        dib.reset();
        pos = {};
        pointerSize = {};
        valid = false;
        started = retryAt = 0;
    }

    bool attach(UINT w, UINT h) {
        // A persistent shader-readable copy keeps the duplication frame lifetime
        // short and allows repainting an unchanged desktop after a window resize.
        D3D11_TEXTURE2D_DESC t{};
        t.Width = w; t.Height = h; t.MipLevels = t.ArraySize = t.SampleDesc.Count = 1;
        t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ComPtr<IDXGISurface> surface;
        D2D1_BITMAP_PROPERTIES1 p{{t.Format, D2D1_ALPHA_MODE_IGNORE},96,96,D2D1_BITMAP_OPTIONS_NONE,nullptr};
        return SUCCEEDED(device->CreateTexture2D(&t, nullptr, copy.GetAddressOf())) &&
            SUCCEEDED(copy.As(&surface)) &&
            SUCCEEDED(draw->CreateBitmapFromDxgiSurface(surface.Get(), &p, desktop.GetAddressOf()));
    }

    bool init(HWND dest, HMONITOR mon) {
        ComPtr<IDXGIFactory2> factory;
        ComPtr<IDXGIAdapter1> adapter;
        ComPtr<IDXGIOutput1> output;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) return false;
        if (mon && !findOutput(factory.Get(),mon,adapter.GetAddressOf(),output.GetAddressOf())) return false;
        // A new LIVE window may start in standby, with only a presentation
        // device. No desktop capture is created until an explicit start().
        if (FAILED(D3D11CreateDevice(adapter.Get(),mon ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
                    nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,
                    device.GetAddressOf(), nullptr, context.GetAddressOf()))) return false;

        ComPtr<IDXGIDevice> dx;
        if (FAILED(device.As(&dx)) ||
            FAILED(D2D1CreateDevice(dx.Get(), nullptr, d2d.GetAddressOf())) ||
            FAILED(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, draw.GetAddressOf()))) return false;
        draw->SetDpi(96,96);

        // A windowed flip chain keeps updating even when other windows cover
        // LIVE. Full-frame redraw on every tick permits FLIP_DISCARD.
        // This is the last fallible step before committing to GPU presentation.
        DXGI_SWAP_CHAIN_DESC1 sc{};
        sc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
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
        cw = ch = 0;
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

    bool black(UINT w, UINT h, bool first) {
        if (!resize(w,h)) return false;
        draw->BeginDraw();
        draw->Clear(D2D1_COLOR_F{0,0,0,1});
        if (FAILED(draw->EndDraw())) return false;
        // The first black frame must not be discarded by DO_NOT_WAIT. Later
        // ticks redraw the matte without blocking the message pump.
        HRESULT hr = first ? swap->Present(0,0) : swap->Present(1,DXGI_PRESENT_DO_NOT_WAIT);
        return SUCCEEDED(hr) || (!first && hr == DXGI_ERROR_WAS_STILL_DRAWING);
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

    bool capture(const Screen& screen) {
        DXGI_OUTDUPL_FRAME_INFO frame{};
        ComPtr<IDXGIResource> resource;
        HRESULT hr = source->AcquireNextFrame(0, &frame, resource.GetAddressOf());
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (!valid) return GetTickCount64() - started < 1500;
        } else {
            if (FAILED(hr)) return false;
            ComPtr<ID3D11Texture2D> tex;
            bool ok = resource && SUCCEEDED(resource.As(&tex));
            if (ok && (!valid || frame.LastPresentTime.QuadPart)) {
                const RECT& full = screen.initial.rcMonitor;
                const RECT& part = screen.area;
                D3D11_TEXTURE2D_DESC actual{};
                tex->GetDesc(&actual);
                ok = actual.Width == UINT(full.right-full.left) &&
                     actual.Height == UINT(full.bottom-full.top) &&
                     actual.Format == DXGI_FORMAT_B8G8R8A8_UNORM;
                if (ok) {
                    // Copy only the crop. Filtering at its edges cannot sample
                    // adjacent desktop pixels, even when scaling down.
                    const D3D11_BOX box{UINT(part.left-full.left),UINT(part.top-full.top),0,
                                        UINT(part.right-full.left),UINT(part.bottom-full.top),1};
                    context->CopySubresourceRegion(copy.Get(),0,0,0,0,tex.Get(),0,&box);
                    valid = true;
                }
            }
            if (frame.LastMouseUpdateTime.QuadPart) pos = frame.PointerPosition;
            if (frame.PointerShapeBufferSize) updatePointer(frame.PointerShapeBufferSize);
            if (FAILED(source->ReleaseFrame()) || !ok) return false;
        }
        return true;
    }

    bool render(UINT w, UINT h, const Screen& screen) {
        const RECT& rect = screen.area;
        const int sw = rect.right-rect.left, sh = rect.bottom-rect.top;
        const auto now = GetTickCount64();
        // Some GPUs bake the hardware cursor into duplication frames. For
        // cursor-free mode use the pointer-free desktop DC as the input.
        if (screen.cursor && !source && now >= retryAt) {
            retryAt = now + 3000;
            duplicate(screen);
        }
        if (source && !capture(screen)) {
            source.Reset();
            pointer.Reset();
            pos = {};
            valid = false;
            retryAt = now + 3000;
        }
        if (!valid) {
            if (!dib) dib.reset(new DesktopDib);
            if (!dib->read(screen)) return false;
            context->UpdateSubresource(copy.Get(),0,nullptr,dib->pixels,UINT(sw)*4,0);
        } else {
            dib.reset();
        }
        if (!resize(w,h)) return false;
        Fit fit(sw,sh,w,h);
        draw->BeginDraw();
        draw->Clear(D2D1_COLOR_F{0,0,0,1});
        draw->DrawBitmap(desktop.Get(), fit.rect());
        if (screen.cursor && pos.Visible && pointer) {
            const float sx = float(fit.w)/sw, sy = float(fit.h)/sh;
            const float x = fit.x+sx*(pos.Position.x - (rect.left-screen.initial.rcMonitor.left));
            const float y = fit.y+sy*(pos.Position.y - (rect.top-screen.initial.rcMonitor.top));
            draw->PushAxisAlignedClip(fit.rect(),D2D1_ANTIALIAS_MODE_ALIASED);
            draw->DrawBitmap(pointer.Get(),
                D2D1_RECT_F{x,y,x+sx*pointerSize.width,y+sy*pointerSize.height});
            draw->PopAxisAlignedClip();
        }
        if (FAILED(draw->EndDraw()) || !screen.matches()) return false;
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
    Screen screen{};
    bool broken = false, secondaryOnly = false, initialized = false;
    std::unique_ptr<Gpu> gpu;
    std::unique_ptr<DesktopDib> dib;

    // Select the presenter once per HWND. In particular, never draw GDI
    // directly into a window that already has an attached flip swap chain.
    void presenter(HMONITOR preferred) {
        if (initialized) return;
        initialized = true;
        gpu.reset(new Gpu);
        if (!gpu->init(dest,preferred)) gpu.reset();
    }

    void detach() {
        screen = {};
        if (gpu) gpu->detach();
        dib.reset();
    }

    bool black(bool first) {
        RECT client{};
        if (!GetClientRect(dest,&client)) return false;
        int w = client.right, h = client.bottom;
        if (w <= 0 || h <= 0 || IsIconic(dest)) {
            // Clear the last valid buffer even if Windows reports an empty
            // client area. The first tick after restore redraws at the new size.
            if (gpu && gpu->cw && gpu->ch) return gpu->black(gpu->cw,gpu->ch,first);
            if (w <= 0 || h <= 0) return true;
        }
        if (gpu) return gpu->black(w,h,first);
        HDC dc = GetDC(dest);
        if (!dc) return false;
        const bool ok = PatBlt(dc,0,0,w,h,BLACKNESS) && GdiFlush();
        ReleaseDC(dest,dc);
        return ok;
    }

    bool fail() {
        detach();
        black(true);
        broken = true;
        return false;
    }

    bool gdi(int w, int h) {
        if (!dib) dib.reset(new DesktopDib);
        if (!dib->read(screen)) return false;
        HDC dc = GetDC(dest);
        if (!dc) return false;
        const int sw = screen.width(), sh = screen.height();
        Fit fit(sw,sh,w,h);
        int saved = SaveDC(dc);
        if (fit.w != w || fit.h != h) {
            ExcludeClipRect(dc,fit.x,fit.y,fit.x+fit.w,fit.y+fit.h);
            PatBlt(dc,0,0,w,h,BLACKNESS);
            RestoreDC(dc,saved);
            saved = SaveDC(dc);
        }
        SetStretchBltMode(dc,COLORONCOLOR);
        const bool ok = screen.matches() &&
            StretchBlt(dc,fit.x,fit.y,fit.w,fit.h,dib->memory,0,0,sw,sh,SRCCOPY);
        RestoreDC(dc,saved);
        ReleaseDC(dest,dc);
        return ok;
    }
};

Video::Video() = default;
Video::~Video() { stop(); }

void Video::window(HWND output) {
    if (state && state->dest == output) return;
    stop();
    state = new State;
    state->dest = output;
}

void Video::configure(bool cursor, bool hideTaskbar, RECT crop) {
    if (includeCursor == cursor && workOnly == hideTaskbar && EqualRect(&region,&crop)) return;
    includeCursor = cursor;
    workOnly = hideTaskbar;
    region = crop;
    if (state && state->screen.handle) {
        if (!state->screen.matches()) { state->fail(); return; }
        start(state->dest,state->screen.handle);
    }
}

bool Video::standby(HWND output) {
    window(output);
    state->detach();
    if (!IsWindow(output)) { state->broken = true; return false; }
    state->presenter(nullptr);
    state->broken = !state->black(true);
    return !failed();
}

bool Video::start(HWND output, HMONITOR display) {
    window(output);
    auto& s = *state;
    if (!IsWindow(output)) { s.detach(); s.broken = true; return false; }
    if (s.screen.handle && !standby(output)) return false;
    if (!s.screen.select(display,s.secondaryOnly,includeCursor,workOnly,region)) return s.fail();
    if (!(s.screen.initial.dwFlags & MONITORINFOF_PRIMARY)) s.secondaryOnly = true;
    s.presenter(display);
    if (s.gpu && !s.gpu->attach(s.screen.width(),s.screen.height())) return s.fail();
    s.broken = false;
    tick();
    return !failed();
}

void Video::tick() {
    if (!state || state->broken) return;
    auto& s = *state;
    if (!s.screen.handle) {
        if (!IsIconic(s.dest)) s.broken = !s.black(false);
        return;
    }
    RECT rect{};
    if (!s.screen.matches() || !GetClientRect(s.dest,&rect)) { s.fail(); return; }
    if (IsIconic(s.dest) || rect.right <= 0 || rect.bottom <= 0) return;
    const bool ok = s.gpu ? s.gpu->render(rect.right,rect.bottom,s.screen)
                          : s.gdi(rect.right,rect.bottom);
    if (!ok) s.fail();
}

void Video::stop() { delete state; state = nullptr; }
bool Video::failed() const { return state && state->broken; }
const wchar_t* Video::status() const {
    if (!state) return L"";
    if (state->broken) return L"Display unavailable";
    if (!state->screen.handle) return L"Standby";
    if (!state->gpu) return L"GDI";
    return state->gpu->dib ? L"GDI → DXGI" : L"DXGI";
}
