#include "audio.hpp"
#include "video.hpp"
#include "tray.hpp"
#include "tracker.hpp"
#include "tvbrowser.hpp"
#include "tabhost.hpp"
#include "tabsession.hpp"
#include "chromesetup.hpp"
#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <cmath>

using Text=std::wstring;
namespace {
constexpr int W=644,H=666;
constexpr COLORREF navy=RGB(21,35,57), green=RGB(88,225,189), muted=RGB(84,101,121),
    paper=RGB(243,246,250), white=RGB(255,255,255), blue=RGB(37,76,176), red=RGB(167,52,61);
enum { C_SCREEN=10,C_ENDPOINT,C_EXCLUDE,C_START,C_REFRESH,C_MUTE,C_INFO,C_MODE,C_TV,C_QUICK,C_TRAY };
constexpr DWORD panelStyle=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
constexpr DWORD liveStyle=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_MINIMIZEBOX|WS_MAXIMIZEBOX;
constexpr UINT sendToTray=WM_APP+87;
UINT taskbarCreated=0;
constexpr wchar_t winClass[]=L"ScreenRelay.Main.1";
constexpr wchar_t previewClass[]=L"ScreenRelay.Program.1";
HINSTANCE instance;
HICON icon;
int dpi=96;
int px(int n){return MulDiv(n,dpi,96);}
RECT rect(int x,int y,int w,int h){return RECT{px(x),px(y),px(x+w),px(y+h)};}
HFONT heading=nullptr,normal=nullptr,bold=nullptr,small=nullptr;
HFONT makeFont(int size,int weight=FW_NORMAL) {
    return CreateFontW(-px(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
}
void dropFonts(){
    for (HFONT f:{heading,normal,bold,small}) if (f) DeleteObject(f);
}
void colorRect(HDC dc,RECT r,COLORREF color,int corner=0){
    auto old=SelectObject(dc,GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc,color);
    auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
    if(corner) RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,px(corner),px(corner));
    else Rectangle(dc,r.left,r.top,r.right,r.bottom);
    SelectObject(dc,old); SelectObject(dc,pen);
}
void label(HDC dc,const Text& t,RECT r,HFONT font,COLORREF color,UINT align=DT_LEFT) {
    auto old=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT); SetTextColor(dc,color);
    DrawTextW(dc,t.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|align);
    SelectObject(dc,old);
}
struct Display {HMONITOR handle; RECT screen,work; Text name,key; bool primary; Text path;};
struct Model {Text friendly,path;};
std::map<Text,Model> models(){
    std::map<Text,Model> result;
    UINT32 np=0,nm=0;
    if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&np,&nm)!=ERROR_SUCCESS) return result;
    std::vector<DISPLAYCONFIG_PATH_INFO> p(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> m(nm);
    if(QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&np,p.data(),&nm,m.data(),nullptr)!=ERROR_SUCCESS) return result;
    for(UINT32 i=0;i<np;++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME s{};
        DISPLAYCONFIG_TARGET_DEVICE_NAME t{};
        s.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(s),p[i].sourceInfo.adapterId,p[i].sourceInfo.id};
        t.header={DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,sizeof(t),p[i].targetInfo.adapterId,p[i].targetInfo.id};
        if(!DisplayConfigGetDeviceInfo(&s.header) && !DisplayConfigGetDeviceInfo(&t.header))
            result[s.viewGdiDeviceName]={t.monitorFriendlyDeviceName,t.monitorDevicePath};
    }
    return result;
}
BOOL CALLBACK addMonitor(HMONITOR mon,HDC,LPRECT,LPARAM ctx){
    MONITORINFOEXW mi{}; mi.cbSize=sizeof(mi);
    if(!GetMonitorInfoW(mon,&mi)) return TRUE;
    auto& out=*reinterpret_cast<std::vector<Display>*>(ctx);
    out.push_back({mon,mi.rcMonitor,mi.rcWork,L"",mi.szDevice,!!(mi.dwFlags&MONITORINFOF_PRIMARY),{}});
    return TRUE;
}
int indexOf(HWND c){return static_cast<int>(SendMessageW(c,CB_GETCURSEL,0,0));}
Text combine(const std::set<Text>& names) {
    Text result;
    for(auto& n:names){if(!result.empty()) result+=L", "; result+=n;}
    return result;
}
struct App {
    HWND main{},live{},screen{},device{},exclude{},run{},refresh{},mute{},help{},mode{},tvButton{},quickBox{},trayButton{};
    TvBrowser tv;
    LiveTray tray;
    bool trayHotkey=false, trayBusy=false;
    void settings(){
        ShowWindow(main,SW_RESTORE);
        SetForegroundWindow(main);
    }
    void trayStatus(){
        SetWindowTextW(trayButton,tray.active()?L"Show LIVE":L"Move to tray");
        if(main)InvalidateRect(main,nullptr,FALSE);
    }
    void restoreLive(){
        if(!live||trayBusy)return;
        if(!tray.active()){
            if(IsIconic(live))ShowWindow(live,SW_RESTORE);
            return;
        }
        trayBusy=true;
        const bool ok=tray.restore();
        trayBusy=false;
        if(!main||!live)return;
        if(!ok){
            settings();
            MessageBoxW(main,L"Windows could not restore LIVE. Stop capture and start it again.",L"ScreenRelay",MB_ICONWARNING);
            return;
        }
        if(!IsWindowVisible(main))ShowWindow(main,SW_SHOWMINNOACTIVE);
        trayStatus();
    }
    void parkLive(bool edge=false){
        if(!live||trayBusy||tray.active())return;
        trayBusy=true;
        if(IsIconic(live))ShowWindow(live,SW_SHOWNOACTIVATE);
        const bool ok=tray.enter(main,live,icon,source.handle,paused,edge);
        trayBusy=false;
        if(!main || !live)return;
        trayStatus();
        if(!ok){
            if(IsIconic(live))ShowWindow(live,SW_RESTORE);
            settings();
            MessageBoxW(main,L"Could not move LIVE to the tray. Leave it behind other windows on the main display.",L"ScreenRelay",MB_ICONINFORMATION);
        }
    }
    void toggleTray(){
        if(tray.active())restoreLive();
        else parkLive();
    }
    void trayCommand(WPARAM w,LPARAM l){
        if(!live || trayBusy)return;
        const auto choice=tray.callback(w,l,paused);
        if(!live||!main||!tray.active())return;
        switch(choice){
            case LiveTray::Open: restoreLive();break;
            case LiveTray::Settings: settings();break;
            case LiveTray::Audio: toggle();break;
            case LiveTray::Alternate:{
                const bool edge=!tray.atEdge();
                restoreLive();
                if(!tray.active())parkLive(edge);
                break;
            }
            case LiveTray::Stop: stop();settings();break;
            case LiveTray::Exit: PostMessageW(main,WM_CLOSE,0,0);break;
            default: break;
        }
    }
    bool suspended()const{return IsIconic(live)&&!tray.active();}
    void handleMinimize(HWND preview){
        if(!live||live!=preview||trayBusy)return;
        if(!tray.active())parkLive();
        else if(!tray.recoverMinimized())restoreLive();
    }
    Text startupNotice;
    bool quickOn() const {return Button_GetCheck(quickBox)==BST_CHECKED;}
    void remember(){
        if(!tabMode())return;
        Text setting=L"off";
        if(quickOn()){
            if(!live)return;
            int j=indexOf(device);
            if(j<0||j>=int(devices.size()))return;
            const auto& d=devices[j];
            quick::Preset p{source.path,d.id};
            if(source.primary||d.main||!p.valid()){
                Button_SetCheck(quickBox,BST_UNCHECKED);
                startupNotice=L"Quick start requires a secondary display and a separate audio output.";
            }else setting=p.encode();
        }
        if(!chromesetup::save(setting))
            startupNotice=L"Could not save your settings for next time.";
    }
    void startup(){
        const Text value=chromesetup::saved();
        Button_SetCheck(quickBox,value==L"off"?BST_UNCHECKED:BST_CHECKED);
        if(!tabReady){
            tabReady=chromesetup::relink(main);
            selectMode();
        }
        if(!tabReady||value.empty()||value==L"off")return;
        std::vector<quick::Device> screens,ports;
        for(const auto& m:monitors)screens.push_back({m.path,m.primary});
        for(const auto& d:devices)ports.push_back({d.id,d.main});
        const auto choice=quick::select(quick::Preset::decode(value),screens,ports);
        if(!choice.ok()){
            warning=L"Devices have changed. Check the display and audio output before starting.";
            InvalidateRect(main,nullptr,FALSE);return;
        }
        SendMessageW(screen,CB_SETCURSEL,choice.screen,0);
        SendMessageW(device,CB_SETCURSEL,choice.output,0);
        if(!(GetAsyncKeyState(VK_SHIFT)&0x8000))start();
    }
    TabSession tab;
    bool tabReady=false;
    bool tabMode() const { return indexOf(mode)==2; }
    void selectMode(){
        const bool one=tabMode();
        ShowWindow(exclude,one?SW_HIDE:SW_SHOWNA);
        ShowWindow(quickBox,one?SW_SHOWNA:SW_HIDE);
        if(!live)SetWindowTextW(run,!one?L"Start":tabReady?L"Open LIVE":L"Connect Chrome");
        SetWindowTextW(tvButton,one?L"Extension…":L"TV Chrome");
        EnableWindow(tvButton,one?!live:(!monitors.empty() && !tv.pending()));
        InvalidateRect(main,nullptr,FALSE);
    }
    void extensionSetup(){
        if(changing || live)return;
        changing=true;
        chromesetup::configure(main);
        changing=false;
        tabReady=chromesetup::ready();
        selectMode();
        InvalidateRect(main,nullptr,FALSE);
    }
    void silence(){
        if(tabMode())audio.muteTab();
        else audio.update({});
    }
    LRESULT receive(WPARAM sender,LPARAM data){
        using namespace tabhost;
        if(!live||!tabMode())return 0;
        Request req{};
        if(!parse(sender,data,req))return 0;
        const auto now=GetTickCount64();
        if(tab.expire(now))audio.muteTab();
        if(!tab.accept(DWORD(sender),req.action==Action::Hello,now))return 0;
        if(req.action==Action::End){
            audio.muteTab();tab.clear();return 0;
        }
        const bool quiet=paused||suspended();
        if(quiet||req.action==Action::Mute||req.action==Action::Hello)audio.muteTab();
        else if(req.action==Action::Pcm)audio.tab(req.samples,882);
        return static_cast<LRESULT>(quiet?Reply::Paused:source.primary?Reply::Primary:Reply::Secondary);
    }
    DWORD identified=0;
    bool tvOnly() const { return indexOf(mode)==1; }
    std::vector<Display> monitors;
    std::vector<Output> devices;
    Display source{};
    Audio audio;
    Video video;
    Tracker tracker;
    relay::Plan plan;
    std::set<Text> blocked;
    Text warning;
    bool paused=false, registered=false, scannerOK=false, changing=false;
    ULONGLONG scanStart=0,displayGeneration=0;
    void layout(bool init,int x=0,int y=0) {
        MONITORINFO area{}; area.cbSize=sizeof(area);
        if(GetMonitorInfoW(MonitorFromWindow(main,MONITOR_DEFAULTTOPRIMARY),&area)){
            int usable=area.rcWork.bottom-area.rcWork.top;
            dpi=std::min(dpi,std::max(64,(usable-8)*96/(H+44)));
        }
        dropFonts();
        heading=makeFont(24,FW_SEMIBOLD); normal=makeFont(16);
        small=makeFont(14); bold=makeFont(16,FW_SEMIBOLD);
        RECT r=rect(0,0,W,H);
        AdjustWindowRectExForDpi(&r,panelStyle,FALSE,0,dpi);
        if(init){
            RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA,0,&wa,0);
            x=wa.left+std::max(0L,(wa.right-wa.left-r.right+r.left)/2);
            y=wa.top+std::max(0L,(wa.bottom-wa.top-r.bottom+r.top)/2);
        }
        SetWindowPos(main,nullptr,x,y,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
        auto place=[](HWND c,int x,int y,int w,int h,HFONT f){
            SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(f),FALSE);
            MoveWindow(c,px(x),px(y),px(w),px(h),TRUE);
        };
        place(screen,36,117,450,280,normal); place(refresh,496,114,112,32,small);
        place(device,36,188,572,250,normal); place(exclude,36,340,572,32,normal);
        place(quickBox,36,342,570,29,small);
        place(mode,36,270,375,180,normal); place(tvButton,421,268,187,36,bold);
        place(trayButton,465,541,155,35,small);
        place(run,22,593,255,50,bold); place(mute,288,593,206,50,bold); place(help,505,593,117,50,normal);
        for(HWND c:{screen,device,mode}) SendMessageW(c,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),px(26));
        SendMessageW(exclude,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELONG(px(6),px(6)));
        InvalidateRect(main,nullptr,TRUE);
    }
    void setup(HWND hwnd){
        main=hwnd;
        auto create=[&](const wchar_t* type,const wchar_t* text,int id,DWORD style,DWORD ex=0) {
            return CreateWindowExW(ex,type,text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,0,0,2,2,main,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
        };
        screen=create(L"COMBOBOX",L"",C_SCREEN,CBS_DROPDOWNLIST|WS_VSCROLL|CBS_HASSTRINGS);
        refresh=create(L"BUTTON",L"Refresh",C_REFRESH,BS_OWNERDRAW);
        device=create(L"COMBOBOX",L"",C_ENDPOINT,CBS_DROPDOWNLIST|WS_VSCROLL|CBS_HASSTRINGS);
        mode=create(L"COMBOBOX",L"",C_MODE,CBS_DROPDOWNLIST|CBS_HASSTRINGS);
        SendMessageW(mode,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Apps on this display"));
        SendMessageW(mode,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"TV Chrome only"));
        SendMessageW(mode,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"One Chrome tab"));
        SendMessageW(mode,CB_SETCURSEL,2,0);
        tvButton=create(L"BUTTON",L"TV Chrome",C_TV,BS_OWNERDRAW);
        exclude=create(L"EDIT",L"",C_EXCLUDE,ES_LEFT|ES_AUTOHSCROLL,WS_EX_CLIENTEDGE);
        quickBox=create(L"BUTTON",L"Open LIVE automatically next time",C_QUICK,BS_AUTOCHECKBOX);
        SendMessageW(exclude,EM_SETLIMITTEXT,1000,0);
        SendMessageW(exclude,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"For example, Spotify.exe, Game.exe"));
        run=create(L"BUTTON",L"Start",C_START,BS_OWNERDRAW);
        mute=create(L"BUTTON",L"Mute stream audio",C_MUTE,BS_OWNERDRAW);
        help=create(L"BUTTON",L"Help",C_INFO,BS_OWNERDRAW);
        trayButton=create(L"BUTTON",L"Move to tray",C_TRAY,BS_OWNERDRAW);
        EnableWindow(trayButton,FALSE);
        EnableWindow(mute,FALSE);
        dpi=GetDpiForWindow(main);
        layout(true); load();
        // Keep the private controls out of the selected display when supported.
#ifndef SCREENRELAY_DOCS
        SetWindowDisplayAffinity(main,0x00000011);
#endif
    }
    void load(){
        if(live) return;
        int i=indexOf(screen), j=indexOf(device);
        Text oldScreen=i>=0&&i<int(monitors.size()) ? monitors[i].key : L"";
        Text oldDevice=j>=0&&j<int(devices.size()) ? devices[j].id : L"";
        SendMessageW(screen,CB_RESETCONTENT,0,0); SendMessageW(device,CB_RESETCONTENT,0,0);
        monitors.clear();
        EnumDisplayMonitors(nullptr,nullptr,addMonitor,reinterpret_cast<LPARAM>(&monitors));
        std::sort(monitors.begin(),monitors.end(),[](auto& a,auto& b){return a.key<b.key;});
        auto friendly=models();
#ifdef SCREENRELAY_DOCS
        // Only the documentation build uses sample hardware and skips quick start.
        monitors={{nullptr,{0,0,2560,1440},{},L"",L"DISPLAY1",true,L""},
                  {nullptr,{2560,0,4480,1080},{},L"",L"DISPLAY2",false,L""}};
        friendly={{L"DISPLAY1",{L"Workspace",L"1"}},{L"DISPLAY2",{L"Living Room TV",L"2"}}};
#endif
        int picked=-1;
        for(int k=0;k<int(monitors.size());++k){
            auto& m=monitors[k]; auto r=m.screen;
            auto p=m.key.find_last_not_of(L"0123456789");
            Text n=m.key.substr(p+1);
            m.name=L"Display "+(n.empty()?std::to_wstring(k+1):n);
            m.path=friendly[m.key].path;
            if(!friendly[m.key].friendly.empty()) m.name+=L"   ·   "+friendly[m.key].friendly;
            m.name+=L"   ·   "+std::to_wstring(r.right-r.left)+L" × "+std::to_wstring(r.bottom-r.top);
            if(m.primary) m.name+=L"   ·   Main";
            SendMessageW(screen,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(m.name.c_str()));
            if(m.key==oldScreen || (picked==-1&&!m.primary)) picked=k;
        }
        SendMessageW(screen,CB_SETCURSEL,picked<0?0:picked,0);
#ifdef SCREENRELAY_DOCS
        devices={{L"Headphones (Default)",L"1",true},{L"Monitor (NVIDIA High Definition Audio)",L"2",false}};
#else
        devices=outputs();
#endif
        picked=-1; int best=-1;
        for(int k=0;k<int(devices.size());++k){
            auto& d=devices[k]; auto n=relay::lower(d.label);
            int rank=d.main?0:1;
            if(!d.main && (n.find(L"nvidia")!=Text::npos || n.find(L"display audio")!=Text::npos ||
                           n.find(L"hdmi")!=Text::npos)) rank=2;
            if(!d.main && n.find(L"monitor")!=Text::npos)rank=3;
            if(d.id==oldDevice) rank=4;
            if(rank>best) {best=rank; picked=k;}
            SendMessageW(device,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(d.label.c_str()));
        }
        SendMessageW(device,CB_SETCURSEL,picked,0);
        warning.clear();
        if(monitors.size()<2) warning=L"Press Win + P, choose Extend, then click Refresh.";
        else if(devices.empty()) warning=L"No active audio outputs. Check your Windows sound settings.";
        EnableWindow(run,warning.empty());
#ifdef SCREENRELAY_DOCS
        tabReady=false;
#else
        tabReady=chromesetup::ready();
#endif
        selectMode();
        InvalidateRect(main,nullptr,FALSE);
    }
    void getBlocked(){
        wchar_t value[1024]{}; GetWindowTextW(exclude,value,1024);
        blocked.clear();
        Text text=relay::lower(value)+L",";
        size_t start=0;
        for(size_t i=0;i<text.size();++i) if(text[i]==L','||text[i]==L';'){
            auto n=text.substr(start,i-start); start=i+1;
            auto last=n.find_last_not_of(L" \t");
            if(last==Text::npos) continue;
            n.resize(last+1); n.erase(0,n.find_first_not_of(L" \t"));
            if(n.size()<4 || n.substr(n.size()-4)!=L".exe") n+=L".exe";
            blocked.insert(n);
        }
    }
    void openTV(){
        int i=indexOf(screen);
        if(changing || tv.pending() || i<0 || i>=int(monitors.size()))return;
        if(!live)getBlocked();
        if(blocked.count(L"chrome.exe")){
            MessageBoxW(main,L"Remove chrome.exe from Always mute before starting.",L"TV Chrome",MB_ICONINFORMATION);
            return;
        }
        SendMessageW(mode,CB_SETCURSEL,1,0);
        warning.clear();
        identified=0; plan={};
        if(live)audio.update({});
        InvalidateRect(main,nullptr,FALSE);
        auto display=live?source.handle:monitors[i].handle;
        const auto generation=displayGeneration;
        EnableWindow(tvButton,FALSE);
        changing=true;
        auto err=tv.open(display);
        changing=false;
        if(!main || generation!=displayGeneration){tv.cancelMove();if(main)EnableWindow(tvButton,TRUE);return;}
        if(!err.empty() || !SetTimer(main,3,200,nullptr)){
            tv.cancelMove(); EnableWindow(tvButton,TRUE);
            if(err.empty())err=L"Move the TV Chrome window to the selected display.";
            MessageBoxW(main,err.c_str(),L"TV Chrome",MB_ICONWARNING);
        }else SetWindowTextW(tvButton,L"Opening…");
    }
    void cancelMove(){
        KillTimer(main,3); tv.cancelMove();
        selectMode();
    }
    void start(){
        if(live||changing) return;
        int i=indexOf(screen), j=indexOf(device);
        if(i<0 || j<0 || indexOf(mode)<0 || i>=int(monitors.size()) || j>=int(devices.size()) || monitors.size()<2) return;
        if(tabMode() && monitors.size()!=2){
            MessageBoxW(main,L"One Chrome tab requires exactly two active displays in Extend mode.",L"ScreenRelay",MB_ICONINFORMATION);return;
        }
        if(tabMode() && !chromesetup::ready()){
            extensionSetup();return;
        }
        getBlocked();
        if(tvOnly() && blocked.count(L"chrome.exe")){
            MessageBoxW(main,L"Remove chrome.exe from Always mute.",L"TV Chrome",MB_ICONINFORMATION);return;
        }
        if(tvOnly() && !tv.pid() && !tv.pending()){
            MessageBoxW(main,L"Click TV Chrome and open a video in the new window. To share other apps, select Apps on this display.",L"TV Chrome",MB_ICONINFORMATION);
            return;
        }
        auto dest=devices[j]; source=monitors[i];
        const auto generation=displayGeneration;
        changing=true;
        Text confirm=L"ScreenRelay will play a copy of the audio through\n\n"+dest.label+L"\n\n";
        if(dest.main) confirm+=L"This is your default output. You may hear an echo. Choose an unused HDMI or DisplayPort output to avoid it.\n\n";
        else confirm+=L"If this display has speakers, turn them down using the display controls. Keep ScreenRelay unmuted in Windows.\n\n";
        if(tabMode())confirm+=L"Viewers will see the entire display. Press Ctrl + Shift + Y on the movie tab to share its audio.\n\n";
        if(tvOnly())confirm+=L"Viewers will see the entire display and may hear all tabs in the separate TV Chrome profile.\n\n";
        confirm+=L"Start capture?";
        if((!tabMode()||dest.main||source.primary) && MessageBoxW(main,confirm.c_str(),L"ScreenRelay   •   Check audio output",
             MB_OKCANCEL|MB_ICONINFORMATION|(dest.main?MB_DEFBUTTON2:0))!=IDOK){changing=false;return;}
        changing=false;
        if(!IsWindow(main) || generation!=displayGeneration)return;
        auto other=std::find_if(monitors.begin(),monitors.end(),[&](const Display& d){return d.handle!=source.handle&&d.primary;});
        if(other==monitors.end()) other=std::find_if(monitors.begin(),monitors.end(),[&](const Display& d){return d.handle!=source.handle;});
        if(other==monitors.end()){load();return;}
        auto a=other->work; auto b=source.screen;
        double scale=std::min({1.0,1920./(b.right-b.left),1080./(b.bottom-b.top),
              (a.right-a.left-50.)/(b.right-b.left),(a.bottom-a.top-100.)/(b.bottom-b.top)});
        RECT q{0,0,LONG(scale*(b.right-b.left)),LONG(scale*(b.bottom-b.top))};
        AdjustWindowRectExForDpi(&q,liveStyle,FALSE,WS_EX_APPWINDOW,GetDpiForWindow(main));
        int w=q.right-q.left,h=q.bottom-q.top;
        int x=a.left+(a.right-a.left-w)/2, y=a.top+(a.bottom-a.top-h)/2;
        live=CreateWindowExW(WS_EX_APPWINDOW,previewClass,L"ScreenRelay LIVE",liveStyle,x,y,w,h,
                              nullptr,nullptr,instance,nullptr);
        if(!live) {stop(L"Could not open the LIVE window.");return;}
        ShowWindow(live,SW_SHOWNOACTIVATE);
        if(!video.start(live,source.handle)){stop(L"Windows could not capture this display.");return;}
        SetWindowPos(live,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        getBlocked(); warning.clear(); paused=false; scanStart=GetTickCount64();
        tab.clear();
        if(!tabMode())tracker.start();
        audio.start(dest.id);
        if(tabMode()){audio.muteTab();EnableWindow(tvButton,FALSE);}
        for(HWND c:{screen,device,refresh,exclude,mode}) EnableWindow(c,FALSE);
        EnableWindow(mute,TRUE); SetWindowTextW(run,L"Stop");
        registered=!!RegisterHotKey(main,1,MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT,VK_F9);
        trayHotkey=!!RegisterHotKey(main,2,MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT,VK_F10);
        EnableWindow(trayButton,TRUE);trayStatus();
        if(!SetTimer(main,1,33,nullptr) || !SetTimer(main,2,90,nullptr)){
            stop(L"Could not start the display refresh timer.");return;
        }
        if(tabMode()){
            startupNotice.clear();
            remember();
            // The preview has no owner. Minimizing the controls leaves LIVE
            // available to Discord and the existing Chrome window undisturbed.
            if(startupNotice.empty() && IsWindowVisible(main))
                ShowWindow(main,SW_SHOWMINNOACTIVE);
        }
        if(main)InvalidateRect(main,nullptr,FALSE);
    }
    void stop(Text reason=L""){
        KillTimer(main,1); KillTimer(main,2); startupNotice.clear(); cancelMove();
        if(registered) UnregisterHotKey(main,1);
        if(trayHotkey)UnregisterHotKey(main,2);
        trayHotkey=false;
        bool inTray=tray.active();
        tray.forget();
        EnableWindow(trayButton,FALSE);trayStatus();
        registered=false;
        HWND old=live;live=nullptr;
        tab.clear(); silence(); audio.stop(); video.stop();
        if(old) DestroyWindow(old);
        tracker.stop(); plan={}; paused=false; scannerOK=false; identified=0;
        warning=std::move(reason);
        if((!warning.empty() && IsIconic(main)) || (inTray && !IsWindowVisible(main)))
            ShowWindow(main,SW_RESTORE);
        for(HWND c:{screen,device,refresh,exclude,mode}) EnableWindow(c,TRUE);
        selectMode();
        EnableWindow(mute,FALSE);
        SetWindowTextW(mute,L"Mute stream audio");
        InvalidateRect(main,nullptr,FALSE);
    }
    void toggle(){
        if(!live) return;
        paused=!paused;
        if(paused) {silence(); plan={};}
        SetWindowTextW(mute,paused?L"Unmute stream audio":L"Mute stream audio");
        tray.update(paused);
        InvalidateRect(main,nullptr,FALSE);
    }
    void timer(WPARAM id){
        if(id==3) {
            if(tv.pending()){
                bool placed=tv.position();
                if(!tv.pending()){
                    cancelMove(); identified=tv.pid(); InvalidateRect(main,nullptr,FALSE);
                    if(!placed) MessageBoxW(main,
                        L"Could not confirm the TV Chrome window position. Move it to the TV manually. Audio stays muted until ScreenRelay identifies the browser.",
                        L"TV Chrome",MB_ICONINFORMATION);
                }
            }
            return;
        }
        if(!live) return;
        if(id==1){
            if(audio.failed()){stop(audio.error());return;}
            if(IsIconic(live)){
                if(tray.active()){
                    if(!trayBusy&&!tray.recoverMinimized())restoreLive();
                }else if(!trayBusy)handleMinimize(live);
                if(!live||IsIconic(live))return;
            }
            RECT r{},common{}; GetWindowRect(live,&r);
            if(IntersectRect(&common,&r,&source.screen) && common.right-common.left>16 && common.bottom-common.top>16) {
                stop(L"LIVE is on the shared display. Restart capture from the other display.");return;
            }
            video.tick(); if(video.failed())stop(L"Display unavailable. Refresh the device list.");
        }else if(id==2){
            if(tabMode()){
                if(tab.expire(GetTickCount64()))audio.muteTab();
            }else{
                auto s=tracker.latest(); scannerOK=s&&s->ok;
                if(!paused && !suspended() && scannerOK){
                    if(tvOnly()){
                        identified=tv.pid();
                        auto windows=windowsOn(source.handle,identified);
                        plan=relay::routeTV(*s,windows,GetCurrentProcessId(),blocked,identified);
                        if(identified && relay::below(*s,identified,GetCurrentProcessId())){
                            stop(L"Audio would be duplicated. Restart ScreenRelay separately from Chrome.");return;
                        }
                    } else if(indexOf(mode)==0) plan=relay::route(*s,windowsOn(source.handle),GetCurrentProcessId(),blocked);
                    else plan={};
                }else plan={};
                audio.update(std::vector<DWORD>(plan.roots.begin(),plan.roots.end()));
            }
            if(IsWindowVisible(main)&&!IsIconic(main)){
                auto region=rect(20,388,605,196);
                InvalidateRect(main,&region,FALSE);
            }
        }
    }
    void drawButton(DRAWITEMSTRUCT* item) {
        auto r=item->rcItem; HDC dc=item->hDC;
        bool primary=item->CtlID==C_START;
        bool active=!(item->itemState&ODS_DISABLED);
        bool pressed=(item->itemState&ODS_SELECTED);
        colorRect(dc,r,(item->CtlID==C_REFRESH || item->CtlID==C_TV) ? white:paper);
        auto bg=primary?(live?red:blue):RGB(221,231,242);
        if(item->CtlID==C_TV)bg=RGB(173,239,218);
        if(pressed) bg=primary?navy:RGB(203,216,231);
        if(!active) bg=RGB(232,237,242);
        colorRect(dc,r,bg,12);
        wchar_t title[128]{}; GetWindowTextW(item->hwndItem,title,128);
        label(dc,title,r,item->CtlID==C_REFRESH?small:bold,!active?RGB(130,142,155):primary?white:navy,DT_CENTER);
        if((item->itemState&ODS_FOCUS)&&!(item->itemState&ODS_NOFOCUSRECT)){
            InflateRect(&r,-px(4),-px(4));DrawFocusRect(dc,&r);
        }
    }
    void paint(HDC target=nullptr){
        PAINTSTRUCT p{};
        HDC dst=target?target:BeginPaint(main,&p);
        HDC dc=CreateCompatibleDC(dst);
        auto bitmap=CreateCompatibleBitmap(dst,px(W),px(H));
        auto old=SelectObject(dc,bitmap);
        colorRect(dc,rect(0,0,W,H),paper);
        colorRect(dc,rect(0,0,W,72),navy);
        DrawIconEx(dc,px(17),px(9),icon,px(54),px(54),0,nullptr,DI_NORMAL);
        label(dc,L"ScreenRelay",rect(78,9,230,32),heading,white);
        label(dc,L"Display sharing for Discord",rect(79,40,360,22),small,RGB(192,208,226));
        label(dc,!live?L"Ready":paused?L"Audio muted":L"Capturing",
              rect(401,15,218,40),bold,!live?white:paused?RGB(255,215,141):green,DT_RIGHT);
        colorRect(dc,rect(21,83,602,301),white,16);
        label(dc,L"Display to share",rect(36,87,570,26),bold,navy);
        label(dc,L"Spare audio output",rect(36,157,570,26),bold,navy);
        int j=indexOf(device);
        bool def=j>=0 && j<int(devices.size()) && devices[j].main;
        label(dc,def?L"The default output can cause echo. Choose an unused HDMI or DisplayPort output.":
                      L"Keep your headphones as the Windows default. Choose an unused output here.",
              rect(36,220,573,24),small,def?red:muted);
        label(dc,L"Audio source",rect(36,244,300,24),bold,navy);
        if(tabMode()){
            label(dc,tabReady?L"Press Ctrl + Shift + Y once on the movie tab.":L"Connect the extension to your usual Chrome profile.",
                  rect(36,309,575,30),bold,navy);
        }else{
            label(dc,L"Always mute",rect(36,306,154,29),bold,navy);
            label(dc,L"Separate EXE names with commas. Discord is excluded.",rect(182,306,425,29),small,muted);
        }
        colorRect(dc,rect(21,397,602,106),white,16);
        label(dc,L"Stream audio",rect(36,403,197,26),bold,navy);
        int level=paused?0:audio.peak();
        for(int k=0;k<32;++k) colorRect(dc,rect(257+11*k,412,8,11),
            level*32>100*k?(k>28?RGB(231,143,41):RGB(22,164,132)):RGB(221,230,238),3);
        Text sources=combine(plan.selected), detail=warning;
        bool problem=!warning.empty();
        if(!live && tabMode()) sources=tabReady?L"Open LIVE, then press Ctrl + Shift + Y on a Chrome tab.":L"The Chrome extension is built into ScreenRelay.";
        else if(!live && tv.pending()) sources=L"Opening TV Chrome…";
        else if(!live && tvOnly() && identified) sources=L"TV Chrome is open. Play a video and click Start.";
        else if(!live) sources=tvOnly()?L"Click TV Chrome and open a video in the new window.":L"Move an app to the shared display to include its audio.";
        else if(paused) sources=L"Stream audio is muted. Discord controls your mic separately.";
        else if(IsIconic(live)) sources=L"Restore ScreenRelay LIVE to resume.";
        else if(tabMode()) sources=!tab.pid?L"Press Ctrl + Shift + Y on the movie tab to share its audio.":
            !audio.live()?L"Tab selected. Keep it active on the shared display.":L"Chrome   ·   Sharing audio from one tab";
        else if(!scannerOK) sources=L"Looking for active audio sessions…";
        else if(tvOnly() && tv.pending()) sources=L"Opening TV Chrome on the selected display…";
        else if(tvOnly() && !identified) sources=L"Browser not found. Click TV Chrome.";
        else if(tvOnly() && sources.empty()) sources=L"Muted. Check the TV Chrome window on the shared display.";
        else if(sources.empty()) sources=L"No eligible apps are playing audio.";
        else if(!audio.live()) sources=L"Connecting   ·   "+sources;
        if(live){
            auto err=audio.error();
            if(!err.empty()){detail=err;problem=true;}
            else if(tabMode() && !startupNotice.empty() && !tab.pid){detail=startupNotice;problem=true;}
            else if(tabMode()){
                detail=Text(video.status())+L"    •    Other tabs and apps are excluded";
                if(registered) detail+=L"    •    Ctrl + Shift + F9";
            }
            else if(!scannerOK && GetTickCount64()-scanStart>2500) {
                detail=L"No audio data. Check your devices and restart capture."; problem=true;
            }else if(!plan.mixed.empty()){
                if(tvOnly()) detail=L"Keep one TV Chrome window on the TV. Other profiles are excluded.";
                else if(plan.mixed.count(L"chrome.exe")) detail=L"Chrome spans multiple displays. Use TV Chrome to isolate its audio.";
                else detail=L"Windows on different displays or minimized. Muted — "+combine(plan.mixed);
                problem=true;
            }else if(tvOnly() && !paused && !IsIconic(live) && scannerOK && !tv.pending() && plan.roots.empty()){
                detail=L"Your usual Chrome is excluded. Open or restore TV Chrome.";
            }else{
                detail=Text(video.status())+L"    •    Sources  ·  "+std::to_wstring(audio.live());
                if(registered) detail+=L"    •    Ctrl + Shift + F9   —   Toggle audio";
            }
        }else if(detail.empty() && tabMode()) detail=tabReady?L"Viewers see the entire display and hear only the selected tab on it.":L"Keep your Chrome profile and Windows audio settings as they are.";
        else if(detail.empty()) detail=tvOnly()?L"All tabs in the separate TV Chrome profile may be heard.":L"Apps with windows on different displays are muted.";
        label(dc,sources,rect(36,431,576,31),normal,blue);
        label(dc,detail,rect(36,463,570,30),small,problem?red:muted);
        label(dc,L"Discord   →   Share Your Screen   →   Applications   →   ScreenRelay LIVE",
              rect(25,513,601,30),bold,navy);
        label(dc,!live?L"Start sharing LIVE in Discord before minimizing it.":
              trayHotkey?L"Ctrl + Shift + F10   •   Move LIVE to the tray or restore it":
                         L"After starting the stream in Discord, minimize LIVE.",
              rect(25,543,435,29),small,muted);
        BitBlt(dst,0,0,px(W),px(H),dc,0,0,SRCCOPY);
        SelectObject(dc,old); DeleteObject(bitmap); DeleteDC(dc); if(!target) EndPaint(main,&p);
    }
    void info(){
        MessageBoxW(main,
         L"1. Select the TV and an unused audio output for the stream. Keep your headphones as the Windows default.\n\n"
         L"2. Connect the extension once. Click Open LIVE. On the existing movie tab, press Ctrl + Shift + Y. No reload is needed. Check chrome://extensions/shortcuts if the shortcut is taken.\n\n"
         L"3. In Discord, share Applications → ScreenRelay LIVE with sound. Viewers can see the entire TV, including notifications. Once sharing starts, minimize LIVE. Click its tray icon to restore it if the picture freezes.\n\n"
         L"4. Play other videos in the same tab. Switching tabs or moving it to the other display mutes the stream. Press the shortcut again on the selected tab to release it. Discord controls your microphone separately.\n\n"
         L"Clear the automatic launch checkbox in Settings to disable quick start. Hold Shift while launching ScreenRelay to skip it once.\n\n"
         L"Other modes let you share audio from apps on a display or a separate TV Chrome profile.",
         L"ScreenRelay   •   Help",MB_ICONINFORMATION|MB_OK);
    }
} app;

LRESULT CALLBACK previewProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg){
        case WM_CLOSE:
            if(h==app.live){
                app.stop();
                if(app.main && IsIconic(app.main))ShowWindow(app.main,SW_RESTORE);
                return 0;
            }
            break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: { PAINTSTRUCT ps{}; BeginPaint(h,&ps);EndPaint(h,&ps);return 0; }
        case WM_SYSCOMMAND:
            if((wp&0xfff0)==SC_MINIMIZE && h==app.live){
                PostMessageW(app.main,sendToTray,reinterpret_cast<WPARAM>(h),0);
                return 0;
            }
            break;
        case WM_SIZE:
            if(wp==SIZE_MINIMIZED && h==app.live)
                PostMessageW(app.main,sendToTray,reinterpret_cast<WPARAM>(h),0);
            break;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
LRESULT CALLBACK mainProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if(taskbarCreated && msg==taskbarCreated){
        if(app.live && app.tray.active() && !app.tray.shellRestarted(app.paused))app.restoreLive();
        return 0;
    }
    switch(msg) {
        case LiveTray::notify: app.trayCommand(wp,lp);return 0;
        case sendToTray: app.handleMinimize(reinterpret_cast<HWND>(wp));return 0;
        case WM_SYSCOMMAND:
            if((wp&0xfff0)==SC_MINIMIZE && app.tray.active()){
                ShowWindow(h,SW_HIDE);return 0;
            }
            break;
        case WM_CREATE: app.setup(h);return 0;
        case WM_COPYDATA: return app.receive(wp,lp);
#ifdef SCREENRELAY_DOCS
        case WM_PRINTCLIENT: app.paint(reinterpret_cast<HDC>(wp));return 0;
#endif
        case WM_PAINT: app.paint();return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DRAWITEM: app.drawButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;
        case WM_TIMER: app.timer(wp);return 0;
        case WM_HOTKEY: if(wp==1)app.toggle();else if(wp==2)app.toggleTray();return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            if(reinterpret_cast<HWND>(lp)==app.quickBox){
                SetBkColor(reinterpret_cast<HDC>(wp),white);
                SetTextColor(reinterpret_cast<HDC>(wp),navy);
                return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
            }
            break;
        case WM_COMMAND: {
            if(HIWORD(wp)==BN_CLICKED){
                switch(LOWORD(wp)){
                    case C_START: if(app.live) app.stop();else app.start();break;
                    case C_MUTE: app.toggle();break;
                    case C_TRAY: app.toggleTray();break;
                    case C_QUICK: app.remember();InvalidateRect(h,nullptr,FALSE);break;
                    case C_TV: if(app.tabMode())app.extensionSetup();else app.openTV();break;
                    case C_REFRESH: app.load();break;
                    case C_INFO: app.info();break;
                }
            }else if(HIWORD(wp)==CBN_SELCHANGE){
                if(LOWORD(wp)==C_SCREEN || LOWORD(wp)==C_MODE) app.cancelMove();
                InvalidateRect(h,nullptr,FALSE);
            }
            return 0;
        }
        case WM_DISPLAYCHANGE:
            ++app.displayGeneration;
            if(app.main && app.screen) {
                app.cancelMove();
                bool was=app.live!=nullptr;
                if(was) app.stop();
                app.load();
                if(was){
                    app.warning=L"Your display layout changed. Select the display again.";
                    if(IsIconic(h))ShowWindow(h,SW_RESTORE);
                }
            }return 0;
        case WM_DPICHANGED: {
            auto r=reinterpret_cast<RECT*>(lp);dpi=HIWORD(wp);
            if(app.main && app.screen) app.layout(false,r->left,r->top);
            return 0;
        }
        case WM_POWERBROADCAST:
            if(wp==PBT_APMSUSPEND && app.live) app.stop(L"Capture stopped before Windows went to sleep.");
            return TRUE;
        case WM_CLOSE: app.stop();DestroyWindow(h);return 0;
        case WM_DESTROY: if(app.live)app.stop();app.main=nullptr;PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}
}
int WINAPI WinMain(HINSTANCE current,HINSTANCE,LPSTR,int) {
    const auto host=tabhost::runIfHost();
    if(host>=0)return host;
    auto existing=FindWindowW(winClass,nullptr);
    if(existing){ ShowWindow(existing,SW_RESTORE);SetForegroundWindow(existing); return 0;}
    instance=current;
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&cc);
    icon=LoadIconW(instance,MAKEINTRESOURCEW(101));
    WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=instance;
    wc.hIcon=icon;wc.hIconSm=icon;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.lpfnWndProc=mainProc;wc.lpszClassName=winClass;
    if(!RegisterClassExW(&wc))return 2;
    wc.lpfnWndProc=previewProc;wc.lpszClassName=previewClass;
    if(!RegisterClassExW(&wc))return 3;
    auto h=CreateWindowExW(0,winClass,L"ScreenRelay   •   Settings",panelStyle,
                          0,0,px(W),px(H),nullptr,nullptr,current,nullptr);
    if(!h) {MessageBoxW(nullptr,L"Could not open Settings.",L"ScreenRelay",MB_ICONERROR);return 4;}
#ifdef SCREENRELAY_DOCS
    Button_SetCheck(app.quickBox,BST_CHECKED);
#else
    app.startup();
#endif
    if(!IsWindow(h))return 0;
    ShowWindow(h,app.live && app.startupNotice.empty()?SW_SHOWMINNOACTIVE:SW_SHOWNORMAL);
    UpdateWindow(h);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) {
        if((msg.hwnd==h || IsChild(h,msg.hwnd)) && IsDialogMessageW(h,&msg))continue;
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    dropFonts();CoUninitialize();return 0;
}
