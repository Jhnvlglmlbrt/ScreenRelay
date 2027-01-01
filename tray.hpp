#pragma once
#include <windows.h>

// The original preview HWND and its render target survive each transition.
// Only the separate control panel may be hidden with SW_HIDE.
class LiveTray {
public:
    static constexpr UINT notify=WM_APP+86;
    enum Command { Nothing=0, Open, Settings, Audio, Alternate, Movie, Game, Diagnose, Scan, Stop, Exit };
    bool active() const { return method!=Shown; }
    bool atEdge() const { return method==Edge; }
    bool enter(HWND owner, HWND preview, HICON image, HMONITOR shared, bool muted, bool edge);
    bool restore();
    void forget();
    bool shellRestarted(bool muted);
    void update(bool muted);
    Command callback(WPARAM w, LPARAM l, bool muted);
    bool recoverMinimized();
private:
    enum Method { Shown, Composed, Edge };
    Method method=Shown;
    HWND panel=nullptr,live=nullptr;
    HICON icon=nullptr;
    WINDOWPLACEMENT saved{};
    bool modern=false;
    bool addIcon(bool muted);
    bool moveAside(HMONITOR shared);
    Command menu(POINT pt,bool muted);
};
