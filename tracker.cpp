#include "tracker.hpp"
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <wrl/client.h>
#include <tlhelp32.h>
#include <dwmapi.h>
#include <utility>
#include <chrono>
using Microsoft::WRL::ComPtr;
using namespace relay;
namespace {
ComPtr<IMMDeviceEnumerator> devices() {
    ComPtr<IMMDeviceEnumerator> e;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(e.GetAddressOf()));
    return e;
}
Name identifier(IMMDevice* d) {
    LPWSTR raw=nullptr;
    if (!d || FAILED(d->GetId(&raw)) || !raw) return {};
    Name s(raw); CoTaskMemFree(raw); return s;
}
ComPtr<IMMDeviceCollection> active(IMMDeviceEnumerator* d) {
    ComPtr<IMMDeviceCollection> items;
    if (d) d->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,items.GetAddressOf());
    return items;
}
bool processes(Snapshot& s) {
    auto h=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if (h==INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{}; pe.dwSize=sizeof(pe);
    if (Process32FirstW(h,&pe)) {
        do {s.procs.emplace(pe.th32ProcessID,Process{pe.th32ParentProcessID,lower(pe.szExeFile)});}
        while (Process32NextW(h,&pe));
    }
    CloseHandle(h);
    return s.procs.size()>1;
}
bool sessions(IMMDeviceEnumerator* e, Snapshot& s) {
    auto list=active(e);
    UINT count=0;
    if (!list || FAILED(list->GetCount(&count))) return false;
    bool success=false;
    for (UINT n=0;n<count;++n) {
        ComPtr<IMMDevice> dev;
        ComPtr<IAudioSessionManager2> mgr;
        ComPtr<IAudioSessionEnumerator> current;
        if (FAILED(list->Item(n,dev.GetAddressOf())) ||
            FAILED(dev->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,
                reinterpret_cast<void**>(mgr.GetAddressOf()))) ||
            FAILED(mgr->GetSessionEnumerator(current.GetAddressOf()))) continue;
        int length=0;
        if (FAILED(current->GetCount(&length))) continue;
        success=true;
        for (int i=0;i<length;++i) {
            ComPtr<IAudioSessionControl> base;
            ComPtr<IAudioSessionControl2> session;
            AudioSessionState state=AudioSessionStateInactive;
            DWORD pid=0;
            if (SUCCEEDED(current->GetSession(i,base.GetAddressOf())) &&
                SUCCEEDED(base->GetState(&state)) && state==AudioSessionStateActive &&
                SUCCEEDED(base.As(&session)) && session->IsSystemSoundsSession()!=S_OK &&
                session->GetProcessId(&pid)==S_OK && pid) s.playing.insert(pid);
        }
    }
    return success;
}
struct Query { HMONITOR display; DWORD tvRoot; std::vector<Window> found; };
BOOL CALLBACK enumWindows(HWND h,LPARAM data) {
    if (!IsWindowVisible(h)) return TRUE;
    auto ex=GetWindowLongPtrW(h,GWL_EXSTYLE);
    if ((ex & (WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE)) && !(ex & WS_EX_APPWINDOW)) return TRUE;
    if (GetWindow(h,GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return TRUE;
    DWORD pid=0;
    GetWindowThreadProcessId(h,&pid);
    if (!pid || pid==GetCurrentProcessId()) return TRUE;
    RECT rect{};
    if (!GetWindowRect(h,&rect) || rect.right<=rect.left || rect.bottom<=rect.top) return TRUE;
    DWORD cloak=0;
    DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloak,sizeof(cloak));
    auto& q=*reinterpret_cast<Query*>(data);
    // Only browser frames of the dedicated instance can authorize capture.
    // Chromium also creates non-content helper windows on the primary display.
    if(q.tvRoot && pid==q.tvRoot) {
        wchar_t cls[80]{};
        if(!GetClassNameW(h,cls,80)) return FALSE;
        if(lstrcmpW(cls,L"Chrome_WidgetWin_1")!=0) return TRUE;
    }
    auto mon=MonitorFromWindow(h,MONITOR_DEFAULTTONULL);
    Location place=(IsIconic(h) || cloak || !mon) ? Location::offscreen :
        (mon==q.display ? Location::target : Location::elsewhere);
    q.found.push_back({pid,place});
    return TRUE;
}
}
std::vector<Output> outputs() {
    constexpr PROPERTYKEY friendly={{0xa45c254e,0xdf1c,0x4efd,{0x80,0x20,0x67,0xd1,0x46,0xa8,0x50,0xe0}},14};
    std::vector<Output> result;
    auto e=devices();
    auto list=active(e.Get());
    UINT count=0;
    if (!list || FAILED(list->GetCount(&count))) return result;
    std::set<Name> standard;
    for (auto type : {eMultimedia,eConsole,eCommunications}) {
        ComPtr<IMMDevice> d;
        if (SUCCEEDED(e->GetDefaultAudioEndpoint(eRender,type,d.GetAddressOf())))
            standard.insert(identifier(d.Get()));
    }
    // With no identifiable default we cannot safely classify a spare port.
    if(standard.empty())return {};
    for (UINT i=0;i<count;++i) {
        ComPtr<IMMDevice> d;
        if (FAILED(list->Item(i,d.GetAddressOf()))) continue;
        auto id=identifier(d.Get()); if (id.empty()) continue;
        Name label=L"Output "+std::to_wstring(i+1);
        ComPtr<IPropertyStore> props;
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ,props.GetAddressOf()))) {
            PROPVARIANT value{};
            if (SUCCEEDED(props->GetValue(friendly,&value)) && value.vt==VT_LPWSTR && value.pwszVal)
                label=value.pwszVal;
            PropVariantClear(&value);
        }
        bool main=standard.count(id)!=0;
        if (main) label=L"⚠  "+label+L"  (default)";
        result.push_back({label,id,main});
    }
    return result;
}
std::vector<Window> windowsOn(HMONITOR display,DWORD tvRoot) {
    Query q{display,tvRoot,{}};
    if (!EnumWindows(enumWindows,reinterpret_cast<LPARAM>(&q))) q.found.clear();
    return q.found;
}
void Tracker::scan() {
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return;
    {
        auto e=devices();
        for (;;) {
            auto s=std::make_shared<Snapshot>();
            auto begin=GetTickCount64();
            s->ok=processes(*s) && sessions(e.Get(),*s);
            if (!s->ok) e=devices();
            std::unique_lock<std::mutex> guard(lock);
            copy=s; updated=begin;
            if (cv.wait_for(guard,std::chrono::milliseconds(330),[this]{return end;})) break;
        }
    }
    CoUninitialize();
}
void Tracker::start() {
    stop(); end=false;
    worker=std::thread(&Tracker::scan,this);
}
void Tracker::stop() {
    if (!worker.joinable()) return;
    {std::lock_guard<std::mutex> guard(lock); end=true;}
    cv.notify_one(); worker.join(); copy.reset();
}
std::shared_ptr<const Snapshot> Tracker::latest() {
    std::lock_guard<std::mutex> guard(lock);
    if (GetTickCount64()-updated>1250) return {};
    return copy;
}

std::set<relay::Name> gameChoices(HMONITOR target) {
    relay::Snapshot s;
    std::set<relay::Name> found;
    if(!processes(s))return found;
    for(const auto& w:windowsOn(target)){
        if(w.location!=relay::Location::target)continue;
        const auto it=s.procs.find(w.pid);
        if(it==s.procs.end())continue;
        const auto name=relay::gameName(it->second.name);
        if(!name.empty())found.insert(name);
    }
    return found;
}
