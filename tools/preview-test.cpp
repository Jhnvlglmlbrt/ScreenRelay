// Run on a clean Windows desktop. The input is a rectangle entirely inside
// our own color swatch. No screenshots, pixels or user data are saved.
#include "../video.hpp"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

static COLORREF color=RGB(32,192,64);
static LRESULT CALLBACK paint(HWND h,UINT message,WPARAM w,LPARAM l){
    if(message==WM_PAINT){
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(h,&ps);
        if(GetWindowLongPtrW(h,GWLP_USERDATA)){
            RECT outer{},center{24,24,184,120};
            GetClientRect(h,&outer);
            FillRect(dc,&outer,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
            auto b=CreateSolidBrush(color);FillRect(dc,&center,b);DeleteObject(b);
        }
        EndPaint(h,&ps);return 0;
    }
    return DefWindowProcW(h,message,w,l);
}
static bool similarColor(COLORREF a,COLORREF b){
    return a!=CLR_INVALID && std::abs(int(GetRValue(a))-GetRValue(b))<16 &&
        std::abs(int(GetGValue(a))-GetGValue(b))<16 &&
        std::abs(int(GetBValue(a))-GetBValue(b))<16;
}
static bool verify(HWND h,Video& v,COLORREF expected){
    for(int tries=0;tries<70;tries++){
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        v.tick();
        if(v.failed() || !IsWindow(h))return false;
        Sleep(25);
        auto dc=GetDC(nullptr);
        bool match=true;
        for(int x:{8,80,150})for(int y:{8,48,88}){
            POINT p{x,y}; ClientToScreen(h,&p);
            if(!similarColor(GetPixel(dc,p.x,p.y),expected))match=false;
        }
        ReleaseDC(nullptr,dc);
        if(match)return true;
    }
    return false;
}
int main(){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=paint;
    cls.lpszClassName=L"ScreenRelay.PixelTest";
    if(!RegisterClassW(&cls))return 1;
    auto create=[&](int x,int width,int height){
        return CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,cls.lpszClassName,L"ScreenRelay test",
            WS_POPUP,x,48,width,height,nullptr,nullptr,cls.hInstance,nullptr);
    };
    HWND input=create(36,208,144),output=create(318,160,96);
    if(!input||!output)return 2;
    SetWindowLongPtrW(input,GWLP_USERDATA,1);
    ShowWindow(input,SW_SHOWNOACTIVATE);UpdateWindow(input);
    ShowWindow(output,SW_SHOWNOACTIVATE);UpdateWindow(output);
    auto monitor=MonitorFromWindow(input,MONITOR_DEFAULTTONULL);
    MONITORINFO mi{};mi.cbSize=sizeof(mi);
    POINT origin{24,24};
    if(!monitor||!GetMonitorInfoW(monitor,&mi)||!ClientToScreen(input,&origin))return 3;
    origin.x-=mi.rcMonitor.left;origin.y-=mi.rcMonitor.top;
    Video v;
    v.configure(false,false,{origin.x,origin.y,origin.x+160,origin.y+96});
    if(!v.start(output,monitor) || !verify(output,v,color))return 4;
    puts("A cropped color field reached the original LIVE window.");
    if(!v.standby(output) || !verify(output,v,RGB(0,0,0)))return 5;
    color=RGB(220,48,40);InvalidateRect(input,nullptr,FALSE);UpdateWindow(input);
    if(!verify(output,v,RGB(0,0,0)))return 6;
    puts("Standby cleared the frame and ignored the changed source.");
    if(!v.start(output,monitor)||!verify(output,v,color))return 7;
    puts("The new frame reached the same LIVE window after resume.");
    if(!v.standby(output)||v.start(output,nullptr)||!v.failed())return 8;
    if(!v.standby(output)||!verify(output,v,RGB(0,0,0)))return 9;
    v.stop();DestroyWindow(output);DestroyWindow(input);
    CoUninitialize();return 0;
}
