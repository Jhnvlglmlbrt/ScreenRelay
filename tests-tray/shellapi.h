#pragma once
#include <windows.h>
constexpr UINT NIM_ADD=0,NIM_MODIFY=1,NIM_DELETE=2,NIM_SETVERSION=4,
    NOTIFYICON_VERSION_4=4,NIF_ICON=2,NIF_TIP=4,NIF_MESSAGE=1,NIF_SHOWTIP=128,
    NIN_SELECT=0x400,NIN_KEYSELECT=0x401;
struct NOTIFYICONDATAW {
    DWORD cbSize; HWND hWnd; UINT uID,uFlags,uCallbackMessage;
    HICON hIcon; wchar_t szTip[128]; UINT uVersion;
};
inline bool Shell_NotifyIconW(UINT action, const NOTIFYICONDATAW* n){
    using namespace fake;
    assert(n->cbSize==sizeof(*n) && n->uID==1 && n->hWnd==panel);
    switch(action){
    case NIM_DELETE: ++s.iconDeletes;s.hasIcon=false;return true;
    case NIM_SETVERSION: assert(s.hasIcon && n->uVersion==4);return s.v4;
    case NIM_ADD:
        assert(!s.hasIcon);++s.iconAdds;
        if(!s.iconOK)return false;
        s.hasIcon=true;break;
    case NIM_MODIFY: assert(s.hasIcon);++s.iconChanges;break;
    default:assert(false);
    }
    assert(n->hIcon==image && n->uFlags==(NIF_TIP|NIF_MESSAGE|NIF_SHOWTIP|NIF_ICON));
    s.tip=n->szTip;
    s.callback=n->uCallbackMessage;
    return true;
}
