#include "tray.hpp"
#include "parking.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <vector>

namespace {
constexpr UINT iconId=1;
NOTIFYICONDATAW data(HWND panel,HICON icon,bool muted) {
    NOTIFYICONDATAW n{};
    n.cbSize=sizeof(n); n.hWnd=panel; n.uID=iconId;
    n.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE|NIF_SHOWTIP;
    n.hIcon=icon;n.uCallbackMessage=LiveTray::notify;
    lstrcpynW(n.szTip,muted?L"ScreenRelay LIVE  •  Stream audio muted. Click to show LIVE.":
              L"ScreenRelay LIVE  •  Capture active. Click to show LIVE.",128);
    return n;
}
bool composeOnly(HWND h,BOOL on){
    // Unlike SW_MINIMIZE, DWMWA_CLOAK preserves the composed DWM surface.
    return SUCCEEDED(DwmSetWindowAttribute(h,DWMWA_CLOAK,&on,sizeof(on)));
}
void taskButton(HWND h,bool show){
    // Preserve the window's styles, owner and identity for the current capture.
    ITaskbarList* bar=nullptr;
    if(FAILED(CoCreateInstance(CLSID_TaskbarList,nullptr,CLSCTX_INPROC_SERVER,
             IID_ITaskbarList,reinterpret_cast<void**>(&bar))))return;
    if(SUCCEEDED(bar->HrInit()) && IsWindow(h)){
        if(show)bar->AddTab(h);else bar->DeleteTab(h);
    }
    bar->Release();
}
parking::Box box(RECT r){
    return {int(r.left),int(r.top),int(r.right),int(r.bottom)};
}
struct Layout {
    HMONITOR home,shared;
    bool found=false,hasSource=false;
    parking::Box primary{};
    std::vector<parking::Box> others;
};
BOOL CALLBACK enumerate(HMONITOR m,HDC,LPRECT r,LPARAM p){
    auto& l=*reinterpret_cast<Layout*>(p);
    if(m==l.home){l.primary=box(*r);l.found=true;}
    else l.others.push_back(box(*r));
    if(m==l.shared)l.hasSource=true;
    return TRUE;
}
}

bool LiveTray::addIcon(bool muted){
    auto n=data(panel,icon,muted);
    if(!Shell_NotifyIconW(NIM_ADD,&n))return false;
    n.uVersion=NOTIFYICON_VERSION_4;
    modern=!!Shell_NotifyIconW(NIM_SETVERSION,&n);
    return true;
}
void LiveTray::update(bool muted){
    if(!active())return;
    auto n=data(panel,icon,muted);
    Shell_NotifyIconW(NIM_MODIFY,&n);
}
bool LiveTray::shellRestarted(bool muted){
    if(!active())return true;
    if(!addIcon(muted))return false;
    taskButton(live,false);
    return true;
}
void LiveTray::forget(){
    if(panel){
        auto n=data(panel,icon,false);
        Shell_NotifyIconW(NIM_DELETE,&n);
    }
    method=Shown; panel=live=nullptr;icon=nullptr;modern=false;
}
bool LiveTray::moveAside(HMONITOR shared){
    HMONITOR home=MonitorFromWindow(live,MONITOR_DEFAULTTONULL);
    if(!home||home==shared)return false;
    Layout layout{};
    layout.home=home;layout.shared=shared;
    if(!EnumDisplayMonitors(nullptr,nullptr,enumerate,reinterpret_cast<LPARAM>(&layout))||
       !layout.found||!layout.hasSource)return false;
    RECT before{};
    if(!GetWindowRect(live,&before))return false;
    parking::Box where{};
    if(!parking::choose(layout.primary,layout.others,before.right-before.left,
                        before.bottom-before.top,where))return false;
    // Do not resize or call ShowWindow on the preview during this move.
    if(!SetWindowPos(live,HWND_BOTTOM,where.left,where.top,0,0,
                     SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER))return false;
    RECT after{},wanted{where.left,where.top,where.right,where.bottom};
    if(GetWindowRect(live,&after) && EqualRect(&after,&wanted) &&
       !IsIconic(live)&&IsWindowVisible(live))return true;
    SetWindowPlacement(live,&saved);
    return false;
}
bool LiveTray::enter(HWND owner,HWND preview,HICON image,HMONITOR shared,bool muted,bool edge){
    if(active() || !IsWindow(owner)||!IsWindowVisible(preview)||IsIconic(preview))return false;
    saved={};saved.length=sizeof(saved);
    if(!GetWindowPlacement(preview,&saved))return false;
    panel=owner;live=preview;icon=image;
    if(!addIcon(muted)){forget();return false;}
    if(!edge && composeOnly(live,TRUE))method=Composed;
    else if(moveAside(shared))method=Edge;
    else {forget();return false;}
    taskButton(live,false);
    if(!active() || !IsWindow(live))return false;
    ShowWindow(panel,SW_HIDE);
    return true;
}
bool LiveTray::restore(){
    if(!active())return true;
    if(method==Composed && !composeOnly(live,FALSE))return false;
    if(method==Edge && !SetWindowPlacement(live,&saved))return false;
    const auto h=live;
    forget();
    taskButton(h,true);
    if(IsIconic(h))ShowWindow(h,SW_RESTORE);
    SetWindowPos(h,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOOWNERZORDER);
    SetForegroundWindow(h);
    return true;
}
bool LiveTray::recoverMinimized(){
    if(!active()||!IsIconic(live))return true;
    // Some shell commands bypass SC_MINIMIZE. Restore the surface without
    // focusing it. The edge placement may have changed, so reveal if needed.
    ShowWindow(live,SW_SHOWNOACTIVATE);
    if(IsIconic(live) || method==Edge)return false;
    if(!composeOnly(live,TRUE))return false;
    taskButton(live,false);
    return true;
}
LiveTray::Command LiveTray::menu(POINT pt,bool muted){
    HMENU m=CreatePopupMenu();
    if(!m)return Nothing;
    AppendMenuW(m,MF_STRING,Open,L"Show LIVE");
    SetMenuDefaultItem(m,Open,FALSE);
    AppendMenuW(m,MF_STRING,Settings,L"Settings");
    AppendMenuW(m,MF_STRING,Audio,muted?L"Unmute stream audio":L"Mute stream audio");
    AppendMenuW(m,MF_STRING,Alternate,atEdge()?L"Use standard tray mode":L"Move off-screen");
    AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    AppendMenuW(m,MF_STRING,Movie,L"Movie preset");
    AppendMenuW(m,MF_STRING,Game,L"Game preset");
    AppendMenuW(m,MF_STRING,Diagnose,L"Why no audio?");
    AppendMenuW(m,MF_STRING,Scan,L"Scan now");
    AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    AppendMenuW(m,MF_STRING,Stop,L"Stop sharing");
    AppendMenuW(m,MF_STRING,Exit,L"Exit ScreenRelay");
    HWND owner=panel;
    SetForegroundWindow(owner);
    auto choice=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,
                                 pt.x,pt.y,owner,nullptr);
    PostMessageW(owner,WM_NULL,0,0);
    DestroyMenu(m);
    return active() && choice>=Open && choice<=Exit ? static_cast<Command>(choice) : Nothing;
}
LiveTray::Command LiveTray::callback(WPARAM w,LPARAM l,bool muted){
    if(!active() || (modern?HIWORD(l):w)!=iconId)return Nothing;
    UINT action=LOWORD(l);
    if(action==NIN_SELECT || action==NIN_KEYSELECT || action==WM_LBUTTONUP)return Open;
    if(action==WM_CONTEXTMENU || (!modern&&action==WM_RBUTTONUP)){
        POINT pt{GET_X_LPARAM(w),GET_Y_LPARAM(w)};
        if(!modern || (pt.x==-1&&pt.y==-1))GetCursorPos(&pt);
        return menu(pt,muted);
    }
    return Nothing;
}
