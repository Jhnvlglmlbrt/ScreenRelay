#pragma once
#include <windows.h>
constexpr UINT DWMWA_CLOAK=13;
inline int DwmSetWindowAttribute(HWND h,UINT attr,const void* ptr,UINT bytes){
    using namespace fake;
    assert(h==preview && attr==DWMWA_CLOAK && bytes==sizeof(BOOL));
    ++s.dwmCalls;
    const bool on=*static_cast<const BOOL*>(ptr)!=0;
    if(!(on?s.enableDwm:s.disableDwm))return -1;
    s.cloak=on;
    return 0;
}
