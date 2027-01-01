#include "tvbrowser.hpp"
#include <exdisp.h>
#include <shlobj.h>
#include <shldisp.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwchar>
#include <string>
using Microsoft::WRL::ComPtr;
namespace {
using Str=std::wstring;
Str folder(int type) {
    wchar_t path[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr,type,nullptr,SHGFP_TYPE_CURRENT,path))) return path;
    return {};
}
bool installed(const Str& path) {
    if (path.size()<12 || _wcsicmp(path.c_str()+path.size()-11,L"\\chrome.exe") ||
        path.find(L'"')!=Str::npos || path[1]!=L':') return false;
    auto attr=GetFileAttributesW(path.c_str());
    return attr!=INVALID_FILE_ATTRIBUTES && !(attr&FILE_ATTRIBUTE_DIRECTORY);
}
Str browserPath() {
    for(int id : {CSIDL_PROGRAM_FILES, CSIDL_PROGRAM_FILESX86, CSIDL_LOCAL_APPDATA}) {
        auto file=folder(id)+L"\\Google\\Chrome\\Application\\chrome.exe";
        if (installed(file)) return file;
    }
    for(HKEY hive : {HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}) {
        wchar_t value[1024]{}; DWORD len=sizeof(value);
        if(RegGetValueW(hive,L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe",
             nullptr,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,value,&len)!=ERROR_SUCCESS) continue;
        Str path=value;
        if(path.size()>1 && path.front()==L'"' && path.back()==L'"') path=path.substr(1,path.size()-2);
        if(installed(path)) return path;
    }
    return {};
}
// Launch from the interactive desktop shell. Discord includes the children
// of the shared app, so starting a browser directly inside our tree could
// duplicate its audio and would bypass the mute and screen-position gates.
HRESULT openInDesktop(const Str& exe,const Str& params) {
    constexpr GUID topBrowser={0x4c96be40,0x915c,0x11cf,{0x99,0xd3,0,0xaa,0,0x4a,0xe8,0x37}};
    ComPtr<IShellWindows> shells;
    HRESULT hr=CoCreateInstance(__uuidof(ShellWindows),nullptr,CLSCTX_LOCAL_SERVER,
                                IID_PPV_ARGS(shells.GetAddressOf()));
    if(FAILED(hr))return hr;
    VARIANT loc{},where{}; loc.vt=VT_I4;loc.lVal=CSIDL_DESKTOP;
    long hwnd=0;
    ComPtr<IDispatch> desktop;
    hr=shells->FindWindowSW(&loc,&where,SWC_DESKTOP,&hwnd,SWFO_NEEDDISPATCH,desktop.GetAddressOf());
    if(hr!=S_OK || !desktop)return E_FAIL;
    ComPtr<IServiceProvider> provider;
    ComPtr<IShellBrowser> browser;
    ComPtr<IShellView> view;
    ComPtr<IShellFolderViewDual> folderView;
    ComPtr<IDispatch> background,app;
    ComPtr<IShellDispatch2> shell;
    if(FAILED(hr=desktop.As(&provider)) ||
       FAILED(hr=provider->QueryService(topBrowser,IID_PPV_ARGS(browser.GetAddressOf()))) ||
       FAILED(hr=browser->QueryActiveShellView(view.GetAddressOf())) || !view ||
       FAILED(hr=view->GetItemObject(SVGIO_BACKGROUND,IID_PPV_ARGS(background.GetAddressOf()))) ||
       !background || FAILED(hr=background.As(&folderView)) ||
       FAILED(hr=folderView->get_Application(app.GetAddressOf())) || !app ||
       FAILED(hr=app.As(&shell))) return FAILED(hr)?hr:E_FAIL;
    BSTR file=SysAllocString(exe.c_str());
    VARIANT args{},empty{},show{};
    args.vt=VT_BSTR; args.bstrVal=SysAllocString(params.c_str());
    show.vt=VT_I4;show.lVal=SW_SHOWNORMAL;
    hr=(file && args.bstrVal)?shell->ShellExecute(file,args,empty,empty,show):E_OUTOFMEMORY;
    SysFreeString(file);VariantClear(&args);
    return hr;
}
struct Search { DWORD pid; HWND hit; };
BOOL CALLBACK findBrowser(HWND h,LPARAM data) {
    auto& query=*reinterpret_cast<Search*>(data);
    DWORD p=0; GetWindowThreadProcessId(h,&p);
    if(p!=query.pid || !IsWindowVisible(h) || GetWindow(h,GW_OWNER) ||
       (GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)) return TRUE;
    wchar_t cls[80]{}; GetClassNameW(h,cls,80);
    if(wcscmp(cls,L"Chrome_WidgetWin_1")!=0) return TRUE;
    query.hit=h;
    return FALSE;
}
HWND browserWindow(DWORD pid){
    Search query{pid,nullptr};
    if(pid) EnumWindows(findBrowser,reinterpret_cast<LPARAM>(&query));
    return query.hit;
}
Str dataDir() {
    auto local=folder(CSIDL_LOCAL_APPDATA);
    if(local.empty())return {};
    return local+L"\\ScreenRelay\\ChromeTV";
}
}
void TvBrowser::detach() {
    if(handle) CloseHandle(handle);
    handle=nullptr; root=0;
}
DWORD TvBrowser::pid(){
    if(dir.empty())dir=dataDir();
    if(dir.empty())return 0;
    // Chromium ProcessSingleton on Windows names its message-only window
    // with the absolute user data directory. No URL or command line is read.
    HWND singleton=FindWindowExW(HWND_MESSAGE,nullptr,L"Chrome_MessageWindow",dir.c_str());
    DWORD p=0;
    if(singleton) GetWindowThreadProcessId(singleton,&p);
    if(p==root && handle && WaitForSingleObject(handle,0)==WAIT_TIMEOUT)return root;
    detach();
    if(!p || p==GetCurrentProcessId())return 0;
    HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,p);
    if(!h)return 0;
    wchar_t path[2048]{};DWORD len=2048;
    if(!QueryFullProcessImageNameW(h,0,path,&len) || len<11 ||
       _wcsicmp(path+len-11,L"\\chrome.exe") || WaitForSingleObject(h,0)!=WAIT_TIMEOUT) {
        CloseHandle(h);return 0;
    }
    handle=h;root=p;
    return root;
}
std::wstring TvBrowser::open(HMONITOR target) {
    cancelMove();
    MONITORINFO mi{}; mi.cbSize=sizeof(mi);
    if(!GetMonitorInfoW(target,&mi)) return L"Refresh the display list and select your TV.";
    dir=dataDir();
    if(dir.empty() || dir.size()>=MAX_PATH-10) return L"Could not locate the TV Chrome profile folder.";
    auto file=browserPath();
    if(file.empty()) return L"Google Chrome not found. Make sure Chrome is installed.";
    if(!browserWindow(pid())){
        auto err=SHCreateDirectoryExW(nullptr,dir.c_str(),nullptr);
        if(err!=ERROR_SUCCESS && err!=ERROR_ALREADY_EXISTS && err!=ERROR_FILE_EXISTS)
            return L"Could not create the TV Chrome profile folder.";
        Str args=L"--user-data-dir=\""+dir+L"\" --no-first-run --no-default-browser-check --new-window about:blank";
        if(FAILED(openInDesktop(file,args))) return L"Could not open Chrome. Start File Explorer and try again.";
    }
    display=target;
    deadline=GetTickCount64()+15000;
    return {};
}
bool TvBrowser::position(){
    if(!pending())return true;
    MONITORINFO mi{};mi.cbSize=sizeof(mi);
    if(GetTickCount64()>deadline || !GetMonitorInfoW(display,&mi)){cancelMove();return false;}
    auto h=browserWindow(pid());
    if(!h)return true;
    if(IsIconic(h) || IsZoomed(h)) {
        if(IsZoomed(h) && MonitorFromWindow(h,MONITOR_DEFAULTTONULL)==display) {
            SetForegroundWindow(h); cancelMove();return true;
        }
        ShowWindowAsync(h,SW_RESTORE);
        return true;
    }
    if(MonitorFromWindow(h,MONITOR_DEFAULTTONULL)!=display) {
        RECT r=mi.rcWork;
        LONG w=r.right-r.left,hgt=r.bottom-r.top;
        SetWindowPos(h,nullptr,r.left+w/20,r.top+hgt/20,w*9/10,hgt*9/10,
                     SWP_NOZORDER|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS);
        return true;
    }
    SetForegroundWindow(h);
    cancelMove();
    return true;
}
