#pragma once
#include <cassert>
#include <cstdint>
#include <cwchar>
#include <string>
#include <vector>

// Subset of Win32 used by LiveTray. Every API operates on the same pair of
// window handles. An attempt to destroy, hide or minimize LIVE fails the test.
using UINT = unsigned;
using DWORD = std::uint32_t;
using LPARAM = std::intptr_t;
using WPARAM = std::uintptr_t;
using BOOL = int;
using HWND = void*;
using HICON = void*;
using HDC = void*;
using HMONITOR = void*;
using HMENU = void*;
struct POINT { int x,y; };
struct RECT { int left,top,right,bottom; };
using LPRECT = RECT*;
struct WINDOWPLACEMENT {
    UINT length, flags, showCmd;
    POINT ptMinPosition,ptMaxPosition;
    RECT rcNormalPosition;
};
#define CALLBACK
constexpr int TRUE=1, FALSE=0;
constexpr UINT WM_NULL=0, WM_APP=0x8000, WM_CONTEXTMENU=0x7b, WM_LBUTTONUP=0x202,
    WM_RBUTTONUP=0x205, SW_HIDE=0, SW_SHOWNOACTIVATE=4, SW_MINIMIZE=6, SW_RESTORE=9,
    MONITOR_DEFAULTTONULL=0, SWP_NOSIZE=1, SWP_NOMOVE=2, SWP_NOACTIVATE=16,
    SWP_NOOWNERZORDER=512, MF_STRING=0, MF_SEPARATOR=0x800, TPM_RETURNCMD=256,
    TPM_RIGHTBUTTON=2, TPM_NONOTIFY=128, CLSCTX_INPROC_SERVER=1;
constexpr auto LOWORD(WPARAM v) { return UINT(v&65535); }
constexpr auto HIWORD(WPARAM v) { return LOWORD(v>>16); }
inline bool FAILED(int hr){return hr<0;}
inline bool SUCCEEDED(int hr){return hr>=0;}
inline wchar_t* lstrcpynW(wchar_t* out,const wchar_t* text,int size){
    assert(std::wcslen(text)<std::size_t(size));
    return std::wcscpy(out,text);
}
inline bool EqualRect(const RECT* a,const RECT* b) {
    return a->left==b->left && a->top==b->top && a->right==b->right && a->bottom==b->bottom;
}
inline HWND const HWND_TOP=nullptr;
inline HWND const HWND_BOTTOM=reinterpret_cast<HWND>(1);

namespace fake {
inline int handles[6];
inline HWND const panel=&handles[0], preview=&handles[1];
inline HICON const image=&handles[2];
inline HMONITOR const home=&handles[3], shared=&handles[4];
inline HMENU const menu=&handles[5];
constexpr RECT original{100,80,1380,800};
struct State {
    HWND foreground=nullptr;
    bool visible=true, iconic=false, panelVisible=true, cloak=false, button=true;
    bool saveOK=true, restoreOK=true, moveOK=true, externalClamp=false;
    bool enableDwm=true, disableDwm=true, recoverOK=true, hasSource=true;
    bool iconOK=true, v4=true, hasIcon=false, hasMenu=true, hasTaskbar=true;
    int saves=0, placements=0, moves=0, liveShows=0, dwmCalls=0, buttonAdds=0, buttonDeletes=0;
    int iconAdds=0, iconChanges=0, iconDeletes=0, menuOpens=0, menuDestroys=0;
    HMONITOR current=home;
    RECT window=original;
    std::wstring tip;
    std::vector<std::wstring> labels;
    std::vector<UINT> commands;
    UINT choice=0, defaultItem=0, callback=0;
    POINT cursor{-550,482}, popup{};
    void (*duringMenu)()=nullptr;
};
inline State s;
}

inline bool IsWindow(HWND h){return h==fake::preview||h==fake::panel;}
inline bool IsWindowVisible(HWND h){
    return h==fake::preview ? fake::s.visible : h==fake::panel && fake::s.panelVisible;
}
inline bool IsIconic(HWND h){assert(h==fake::preview);return fake::s.iconic;}
inline bool GetWindowPlacement(HWND h,WINDOWPLACEMENT* p){
    using namespace fake;
    assert(h==preview && p->length==sizeof(*p));
    ++s.saves;
    *p={sizeof(*p),2,1,{-5,-7},{1,12},s.window};
    return s.saveOK;
}
inline bool SetWindowPlacement(HWND h,const WINDOWPLACEMENT* p){
    using namespace fake;
    assert(h==preview && p->length==sizeof(*p) && p->flags==2 && p->showCmd==1);
    assert(p->ptMinPosition.x==-5 && p->ptMaxPosition.y==12);
    assert(EqualRect(&p->rcNormalPosition,&original));
    ++s.placements;
    if(!s.restoreOK)return false;
    s.window=p->rcNormalPosition;
    s.iconic=false;
    return true;
}
inline bool ShowWindow(HWND h,UINT cmd){
    using namespace fake;
    if(h==panel){
        assert(cmd==SW_HIDE && s.hasIcon);
        s.panelVisible=false;
    }else{
        assert(h==preview && (cmd==SW_RESTORE||cmd==SW_SHOWNOACTIVATE));
        ++s.liveShows;
        if(s.recoverOK)s.iconic=false;
    }
    return true;
}
inline bool GetWindowRect(HWND h,RECT* r){assert(h==fake::preview);*r=fake::s.window;return true;}
inline bool SetWindowPos(HWND h, HWND z, int x,int y,int,int,UINT flags){
    using namespace fake;
    assert(h==preview && (flags&SWP_NOSIZE) && (flags&SWP_NOOWNERZORDER));
    if(z==HWND_TOP){assert(flags==(SWP_NOMOVE|SWP_NOSIZE|SWP_NOOWNERZORDER));return true;}
    assert(z==HWND_BOTTOM && flags==(SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER));
    ++s.moves;
    if(!s.moveOK)return false;
    if(s.externalClamp)++x;
    s.window={x,y,x+s.window.right-s.window.left,y+s.window.bottom-s.window.top};
    return true;
}
inline bool SetForegroundWindow(HWND h){assert(IsWindow(h));fake::s.foreground=h;return true;}
inline HMONITOR MonitorFromWindow(HWND h,UINT mode){
    assert(h==fake::preview && mode==MONITOR_DEFAULTTONULL);
    return fake::s.current;
}
inline bool EnumDisplayMonitors(HDC,LPRECT,BOOL (*fn)(HMONITOR,HDC,LPRECT,LPARAM),LPARAM p){
    RECT a{0,0,1920,1080},b{1920,0,3840,1080};
    return fn(fake::home,nullptr,&a,p) && (!fake::s.hasSource||fn(fake::shared,nullptr,&b,p));
}

inline HMENU CreatePopupMenu(){
    fake::s.labels.clear(); fake::s.commands.clear();
    return fake::s.hasMenu ? fake::menu : nullptr;
}
inline void AppendMenuW(HMENU h,UINT flags,UINT id,const wchar_t* label){
    assert(h==fake::menu && (label?flags==MF_STRING:flags==MF_SEPARATOR));
    fake::s.labels.emplace_back(label?label:L"");
    fake::s.commands.push_back(id);
}
inline void SetMenuDefaultItem(HMENU h,UINT id,BOOL pos){
    assert(h==fake::menu && !pos); fake::s.defaultItem=id;
}
inline UINT TrackPopupMenuEx(HMENU h,UINT flags,int x,int y,HWND owner,void*){
    using namespace fake;
    assert(h==menu && owner==panel && s.foreground==owner);
    assert(flags==(TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY));
    s.popup={x,y};++s.menuOpens;
    if(s.duringMenu)s.duringMenu();
    return s.choice;
}
inline void DestroyMenu(HMENU h){assert(h==fake::menu);++fake::s.menuDestroys;}
inline void GetCursorPos(POINT* p){*p=fake::s.cursor;}
inline void PostMessageW(HWND h,UINT msg,WPARAM,LPARAM){assert(h==fake::panel && msg==WM_NULL);}
