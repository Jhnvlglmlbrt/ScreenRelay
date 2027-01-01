#pragma once
#include <windows.h>
#include <string>

// Handles only the Chrome profile created by this feature. Never terminates Chrome.
class TvBrowser {
    std::wstring dir;
    HANDLE handle=nullptr;
    DWORD root=0;
    HMONITOR display=nullptr;
    ULONGLONG deadline=0;
    void detach();
public:
    TvBrowser() = default;
    ~TvBrowser(){detach();}
    TvBrowser(const TvBrowser&)=delete;
    TvBrowser& operator=(const TvBrowser&)=delete;
    std::wstring open(HMONITOR target);
    DWORD pid();
    bool position();
    bool pending() const { return deadline!=0; }
    void cancelMove(){deadline=0;display=nullptr;}
};
