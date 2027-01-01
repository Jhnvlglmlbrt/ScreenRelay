#pragma once
#include <windows.h>
constexpr int CLSID_TaskbarList=1,IID_ITaskbarList=2;
struct ITaskbarList {
    int HrInit(){return 0;}
    void AddTab(HWND h){assert(h==fake::preview);fake::s.button=true;++fake::s.buttonAdds;}
    void DeleteTab(HWND h){assert(h==fake::preview);fake::s.button=false;++fake::s.buttonDeletes;}
    void Release(){}
};
inline int CoCreateInstance(int cls,void*,int,int iid,void** out){
    static ITaskbarList bar;
    assert(cls==CLSID_TaskbarList && iid==IID_ITaskbarList);
    if(!fake::s.hasTaskbar)return -1;
    *out=&bar;
    return 0;
}
