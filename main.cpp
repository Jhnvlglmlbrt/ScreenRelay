#include "audio.hpp"
#include "session.hpp"
#include "displayoptions.hpp"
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
constexpr int W=644,H=713;
constexpr COLORREF navy=RGB(21,35,57), green=RGB(88,225,189), muted=RGB(84,101,121),
    paper=RGB(243,246,250), white=RGB(255,255,255), blue=RGB(37,76,176), red=RGB(167,52,61);
enum { C_SCREEN=10,C_ENDPOINT,C_EXCLUDE,C_START,C_REFRESH,C_MUTE,C_INFO,C_MODE,C_TV,C_QUICK,C_TRAY,C_MOVIE,C_GAME,C_DIAG,C_VIDEO,C_NAME };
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
        {
            // A cloned source maps to multiple targets and has no unique path.
            if(!result.emplace(s.viewGdiDeviceName,Model{t.monitorFriendlyDeviceName,t.monitorDevicePath}).second)
                result[s.viewGdiDeviceName].path.clear();
        }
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
    HWND movieButton{},gameButton{},diagnoseButton{},videoButton{},gameField{};
    DisplayOptions options;
    Text game,tabReason,waitingReason,endpoint;
    bool probing=false,tabError=false, movieKey=false, gameKey=false, checking=false;
    quick::Preset original;
    session::Recovery recovery;
    ULONGLONG signalAt=0;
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
            case LiveTray::Movie: preset(session::Movie);break;
            case LiveTray::Game: preset(session::Game);break;
            case LiveTray::Diagnose: diagnose();break;
            case LiveTray::Scan: scanNow();break;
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
            }else{
                const auto& r=options.crop;
                quick::Launch profile{p,int(source.screen.right-source.screen.left),int(source.screen.bottom-source.screen.top),
                    options.fps,options.maxHeight,options.cursor,options.hideTaskbar,int(r.left),int(r.top),int(r.right),int(r.bottom)};
                setting=profile.encode();
                if(setting.empty())setting=L"off";
            }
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
        const auto profile=quick::Launch::decode(value);
        const auto choice=quick::select(profile.devices,screens,ports);
        if(!choice.ok()){
            warning=L"Devices have changed. Check the display and audio output before starting.";
            InvalidateRect(main,nullptr,FALSE);return;
        }
        SendMessageW(screen,CB_SETCURSEL,choice.screen,0);
        SendMessageW(device,CB_SETCURSEL,choice.output,0);
        const auto& d=monitors[choice.screen];
        options={bool(profile.cursor),bool(profile.workOnly),profile.fps,profile.limit,
                 {profile.left,profile.top,profile.right,profile.bottom}};
        if(!profile.fits(d.screen.right-d.screen.left,d.screen.bottom-d.screen.top)||
           !options.valid(d.screen,d.work)){
            warning=L"Display resolution changed. Review the crop in Video settings before you start.";
            InvalidateRect(main,nullptr,FALSE);return;
        }
        if(!(GetAsyncKeyState(VK_SHIFT)&0x8000))start();
    }
    TabSession tab;
    bool tabReady=false;
    bool tabMode() const { return indexOf(mode)==session::Movie; }
    bool gameMode() const { return indexOf(mode)==session::Game; }
    void selectMode(){
        const bool one=tabMode();
        ShowWindow(exclude,(one||gameMode())?SW_HIDE:SW_SHOWNA);
        ShowWindow(gameField,gameMode()?SW_SHOWNA:SW_HIDE);
        ShowWindow(quickBox,one?SW_SHOWNA:SW_HIDE);
        if(!live)SetWindowTextW(run,!one?L"Start":tabReady?L"Open LIVE":L"Connect Chrome");
        SetWindowTextW(tvButton,one?L"Extension…":gameMode()?L"Choose game…":L"TV Chrome");
        EnableWindow(tvButton,one?!live:(!monitors.empty() && !tv.pending() && !recovery.waiting));
        InvalidateRect(movieButton,nullptr,FALSE);
        InvalidateRect(gameButton,nullptr,FALSE);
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
        if(probing)return;
        if(tabMode())audio.muteTab();
        else audio.update({});
    }
    LRESULT receive(WPARAM sender,LPARAM data){
        using namespace tabhost;
        if(!live||!session::keepTab(indexOf(mode),tab.pid,DWORD(sender)))return 0;
        Request req{};
        if(!parse(sender,data,req))return 0;
        const auto now=GetTickCount64();
        if(tab.expire(now) && tabMode() && !recovery.waiting)audio.muteTab();
        if(!tab.accept(DWORD(sender),req.action==Action::Hello,now))return 0;
        if(req.action==Action::End){
            if(tabMode()&&!probing)audio.muteTab();
            tab.clear();if(!tabError)tabReason.clear();return 0;
        }
        const bool quiet=session::tabPaused(indexOf(mode),paused,suspended(),recovery.waiting);
        // Keep the existing tab connected while Game is active. Its packets
        // must never switch the process mixer into tab-only mode.
        if(gameMode()||recovery.waiting){
            if(req.action==Action::Mute&&req.captureError){tabReason=req.reason;tabError=true;}
            return static_cast<LRESULT>(Reply::Paused);
        }
        if(req.action==Action::Mute){tabReason=req.reason;tabError=req.captureError;signalAt=0;}
        if(req.action==Action::Hello){tabReason.clear();tabError=false;signalAt=0;}
        if(quiet||req.action==Action::Mute||req.action==Action::Hello)audio.muteTab();
        else if(req.action==Action::Pcm){tabReason.clear();tabError=false;audio.tab(req.samples,882);}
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
        place(gameField,36,340,572,32,normal);
        place(movieButton,22,395,137,36,bold);
        place(gameButton,169,395,134,36,bold);
        place(videoButton,313,395,124,36,bold);
        place(diagnoseButton,447,395,175,36,bold);
        place(trayButton,465,588,155,35,small);
        place(run,22,640,255,50,bold); place(mute,288,640,206,50,bold); place(help,505,640,117,50,normal);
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
        SendMessageW(mode,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Game only"));
        SendMessageW(mode,CB_SETCURSEL,session::Movie,0);
        tvButton=create(L"BUTTON",L"TV Chrome",C_TV,BS_OWNERDRAW);
        exclude=create(L"EDIT",L"",C_EXCLUDE,ES_LEFT|ES_AUTOHSCROLL,WS_EX_CLIENTEDGE);
        quickBox=create(L"BUTTON",L"Open LIVE automatically next time",C_QUICK,BS_AUTOCHECKBOX);
        SendMessageW(exclude,EM_SETLIMITTEXT,1000,0);
        SendMessageW(exclude,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"For example, Spotify.exe, Game.exe"));
        run=create(L"BUTTON",L"Start",C_START,BS_OWNERDRAW);
        mute=create(L"BUTTON",L"Mute stream audio",C_MUTE,BS_OWNERDRAW);
        help=create(L"BUTTON",L"Help",C_INFO,BS_OWNERDRAW);
        movieButton=create(L"BUTTON",L"Movie",C_MOVIE,BS_OWNERDRAW);
        gameButton=create(L"BUTTON",L"Game",C_GAME,BS_OWNERDRAW);
        videoButton=create(L"BUTTON",L"Video…",C_VIDEO,BS_OWNERDRAW);
        diagnoseButton=create(L"BUTTON",L"Why no audio?",C_DIAG,BS_OWNERDRAW);
#ifdef SCREENRELAY_DOCS
        game=L"game.exe";
#else
        game=loadGame();
#endif
        gameField=create(L"EDIT",game.c_str(),C_NAME,ES_LEFT|ES_AUTOHSCROLL,WS_EX_CLIENTEDGE);
        SendMessageW(gameField,EM_SETLIMITTEXT,255,0);
        SendMessageW(gameField,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Example: Game.exe"));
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
    static std::vector<Display> enumerate(){
        std::vector<Display> list;
        EnumDisplayMonitors(nullptr,nullptr,addMonitor,reinterpret_cast<LPARAM>(&list));
        std::sort(list.begin(),list.end(),[](auto& a,auto& b){return a.key<b.key;});
        auto friendly=models();
#ifdef SCREENRELAY_DOCS
        // Only the documentation build uses sample hardware and skips quick start.
        list={{nullptr,{0,0,2560,1440},{},L"",L"DISPLAY1",true,L""},
                  {nullptr,{2560,0,4480,1080},{},L"",L"DISPLAY2",false,L""}};
        friendly={{L"DISPLAY1",{L"Workspace",L"1"}},{L"DISPLAY2",{L"Living Room TV",L"2"}}};
#endif
        for(int k=0;k<int(list.size());++k){
            auto& m=list[k]; auto r=m.screen;
            auto p=m.key.find_last_not_of(L"0123456789");
            Text n=m.key.substr(p+1);
            m.name=L"Display "+(n.empty()?std::to_wstring(k+1):n);
            m.path=friendly[m.key].path;
            if(!friendly[m.key].friendly.empty()) m.name+=L"   ·   "+friendly[m.key].friendly;
            m.name+=L"   ·   "+std::to_wstring(r.right-r.left)+L" × "+std::to_wstring(r.bottom-r.top);
            if(m.primary) m.name+=L"   ·   Main";
        }
        return list;
    }
    void load(){
        if(live)return;
        int i=indexOf(screen), j=indexOf(device);
        Text oldScreen=i>=0&&i<int(monitors.size()) ? monitors[i].key : L"";
        Text oldDevice=j>=0&&j<int(devices.size()) ? devices[j].id : L"";
        SendMessageW(screen,CB_RESETCONTENT,0,0); SendMessageW(device,CB_RESETCONTENT,0,0);
        monitors=enumerate();
        int picked=-1;
        for(int k=0;k<int(monitors.size());++k){
            const auto& m=monitors[k];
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
    Text loadGame() const {
        wchar_t value[256]{};DWORD len=sizeof(value);
        if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\ScreenRelay",L"GameExe",RRF_RT_REG_SZ,
                       nullptr,value,&len)!=ERROR_SUCCESS)return {};
        return relay::gameName(value);
    }
    void saveGame(){
        if(game.empty())return;
        if(RegSetKeyValueW(HKEY_CURRENT_USER,L"Software\\ScreenRelay",L"GameExe",REG_SZ,
                           game.c_str(),DWORD((game.size()+1)*sizeof(wchar_t)))!=ERROR_SUCCESS)
            warning=L"Could not save your game for next time.";
    }
    bool readGame(){
        wchar_t value[256]{};
        GetWindowTextW(gameField,value,256);
        game=relay::gameName(value);
        return !game.empty();
    }
    void configureVideo(){
        int k=indexOf(screen);
        if(live||changing||k<0||k>=int(monitors.size()))return;
        const auto display=monitors[k];
        const auto generation=displayGeneration;
        auto requested=options;
        changing=true;
        const bool ok=requested.edit(instance,main,display.screen,display.work);
        changing=false;
        if(ok && generation==displayGeneration){
            options=requested;
            InvalidateRect(main,nullptr,FALSE);
        }
    }
    void chooseGame(){
        if(!gameMode() || changing || recovery.waiting)return;
        int k=indexOf(screen);
        if(k<0 || k>=int(monitors.size()))return;
        const auto generation=displayGeneration;
        const auto open=gameChoices(live?source.handle:monitors[k].handle);
        if(open.empty()){
            MessageBoxW(main,L"Open the game on the shared display first. You can also type its EXE name before starting LIVE.",L"Choose game",MB_ICONINFORMATION);return;
        }
        auto popup=CreatePopupMenu();if(!popup)return;
        UINT id=0;
        for(auto name:open){
            for(auto pos=name.find(L'&');pos!=Text::npos;pos=name.find(L'&',pos+2))
                name.insert(pos,1,L'&');
            AppendMenuW(popup,MF_STRING,++id,name.c_str());
        }
        RECT r{};GetWindowRect(tvButton,&r);
        changing=true;
        UINT selected=TrackPopupMenuEx(popup,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,
                                       r.left,r.bottom,main,nullptr);
        changing=false;
        DestroyMenu(popup);
        if(!main||!selected||selected>open.size()||generation!=displayGeneration||!gameMode())return;
        if(live){audio.stop();plan={};signalAt=0;}
        game=*std::next(open.begin(),int(selected)-1);
        SetWindowTextW(gameField,game.c_str());saveGame();
        if(live && !recovery.waiting)startSound();
        InvalidateRect(main,nullptr,FALSE);
    }
    void startSound(bool reuseOutput=false){
        scanStart=GetTickCount64();signalAt=0;scannerOK=false;plan={};
        if(!tabMode())tracker.start();
        if(!reuseOutput)audio.start(endpoint);
        probing=false;
        if(tabMode())audio.muteTab();
    }
    void preset(int target){
        if(!main||changing||checking||(target!=session::Movie&&target!=session::Game))return;
        if(live && target==session::Movie && (!tabReady||monitors.size()!=2)){
            // Never leave process audio running after a request to isolate a tab.
            if(!paused)toggle();
            settings();
            MessageBoxW(main,L"Stream audio is muted. Stop LIVE, connect the Chrome extension and use two displays in Extend mode.",L"Movie preset",MB_ICONINFORMATION);
            return;
        }
        if(live && indexOf(mode)!=target){
            silence();audio.stop();probing=false;tracker.stop();plan={};scannerOK=false;signalAt=0;
            if(!tabError)tabReason.clear();
        }else if(indexOf(mode)==target){
            if(live && gameMode() && game.empty())settings();
            return;
        }
        SendMessageW(mode,CB_SETCURSEL,target,0);
        cancelMove();
        if(!live)return;
        if(gameMode()){readGame();saveGame();}
        if(!recovery.waiting)startSound();
        if(gameMode()&&game.empty())settings();
        InvalidateRect(main,nullptr,FALSE);
    }
    void standby(Text reason){
        if(!live)return;
        if(!original.valid()){
            stop(reason+L" Select the display and output again.");
            const auto prior=warning;
            load();if(warning.empty())warning=prior;
            return;
        }
        const bool first=!recovery.waiting;
        if(probing){audio.stop();probing=false;}
        recovery.begin(GetTickCount64());
        waitingReason=std::move(reason);
        if(first){
            silence();
            if(!video.standby(live)){stop(L"Could not clear the video. Restart LIVE.");return;}
            audio.stop();tracker.stop();plan={};signalAt=0;scannerOK=false;
            tray.update(true);
        }
        selectMode();
    }
    void updateChoices(std::vector<Display> current,std::vector<Output> ports,int d,int j){
        monitors=std::move(current);devices=std::move(ports);
        SendMessageW(screen,CB_RESETCONTENT,0,0);
        for(const auto& item:monitors)
            SendMessageW(screen,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.name.c_str()));
        SendMessageW(screen,CB_SETCURSEL,d,0);
        SendMessageW(device,CB_RESETCONTENT,0,0);
        for(const auto& item:devices)
            SendMessageW(device,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.label.c_str()));
        SendMessageW(device,CB_SETCURSEL,j,0);
    }
    void inspectDevices(){
        if(!live||checking||!original.valid()||(recovery.waiting&&GetTickCount64()<recovery.next))return;
        checking=true;
        const auto generation=displayGeneration;
        auto current=enumerate();auto ports=outputs();
        checking=false;
        if(!live || generation!=displayGeneration)return;
        std::vector<quick::Device> displays,audioPorts;
        for(const auto& m:current)displays.push_back({m.path,m.primary});
        for(const auto& d:ports)audioPorts.push_back({d.id,d.main});
        const auto m=session::identify(original,displays,audioPorts);
        const auto now=GetTickCount64();
        if(!recovery.waiting){
            if(!m.ok()){standby(m.message());return;}
            const auto& d=current[m.display];
            if(source.handle!=d.handle || !EqualRect(&source.screen,&d.screen) ||
               (options.hideTaskbar&&!EqualRect(&source.work,&d.work))){
                standby(L"Display geometry changed. Rechecking the original devices.");return;
            }
            recovery.reset(now);return;
        }
        auto wait=[&](Text reason){
            if(probing){audio.stop();probing=false;}
            waitingReason=std::move(reason);
            recovery.candidate.clear();recovery.next=now+1200;
            InvalidateRect(main,nullptr,FALSE);
        };
        if(!m.ok()){wait(m.message());return;}
        const auto& d=current[m.display];
        if(!options.valid(d.screen,d.work)){
            wait(L"The selected area no longer fits. Stop LIVE and check Video settings.");return;
        }
        if(options.crop.right && (d.screen.right-d.screen.left!=source.screen.right-source.screen.left ||
            d.screen.bottom-d.screen.top!=source.screen.bottom-source.screen.top)){
            wait(L"Restore the original resolution or stop LIVE to choose a new area.");return;
        }
        RECT liveRect{},overlap{};
        if(!GetWindowRect(live,&liveRect)||IsIconic(live)||
           (IntersectRect(&overlap,&liveRect,&d.screen) && overlap.right-overlap.left>16 && overlap.bottom-overlap.top>16)){
            wait(L"Restore LIVE on the main display to continue.");return;
        }
        auto signature=std::to_wstring(reinterpret_cast<UINT_PTR>(d.handle))+L"/"+d.key;
        for(auto v:{d.screen.left,d.screen.top,d.screen.right,d.screen.bottom,
                    d.work.left,d.work.top,d.work.right,d.work.bottom})
            signature+=L"/"+std::to_wstring(v);
        if(!recovery.ready(now,signature)){
            waitingReason=L"Original devices detected. Checking the display layout…";
            InvalidateRect(main,nullptr,FALSE);return;
        }
        // Open the exact spare endpoint in silence first. A listed endpoint
        // can still be unavailable, for example during exclusive playback.
        if(!probing){
            audio.start(endpoint);probing=true;
            waitingReason=L"Checking the spare audio output…";
            recovery.next=now+350;
            InvalidateRect(main,nullptr,FALSE);return;
        }
        if(audio.failed()){wait(audio.error());return;}
        if(!audio.outputReady())return;
        if(!video.start(live,d.handle)){
            if(!video.standby(live)){stop(L"Video is unavailable. Restart LIVE.");return;}
            wait(L"Waiting for Windows to make the display available.");return;
        }
        source=d;
        updateChoices(std::move(current),std::move(ports),m.display,m.endpoint);
        recovery.reset(now);waitingReason.clear();
        if(!tabError)tabReason.clear();
        startSound(true);tray.update(paused);selectMode();
    }
    void scanNow(){
        if(!live){load();return;}
        if(!original.valid()){
            if(!tabMode()){audio.update({});tracker.start();plan={};}
            return;
        }
        if(!recovery.waiting)recovery.next=0;
        inspectDevices();
        if(live && !recovery.waiting && !tabMode()){
            audio.update({});tracker.start();plan={};scannerOK=false;scanStart=GetTickCount64();
        }
    }
    Text diagnosis() const {
        using session::Signal;
        session::AudioStatus status;
        status.live=live!=nullptr;status.waiting=recovery.waiting;status.muted=paused;
        status.minimized=live&&suspended();status.hasTab=tab.pid!=0||tabError;
        status.tabBlocked=!tabReason.empty();status.hasGame=!game.empty();
        status.scanning=!scannerOK;status.mixed=!plan.mixed.empty();status.eligible=!plan.roots.empty();
        status.connected=audio.live()>0;status.signal=signalAt && GetTickCount64()-signalAt<=1800;
        status.mode=indexOf(mode);
        const auto error=audio.error();
        if(!error.empty()&&!paused&&!recovery.waiting)return error+L"\nCheck the selected output and click Scan now.";
        switch(status.state()){
            case Signal::Waiting:return waitingReason;
            case Signal::Stopped:
                if(!warning.empty())return warning;
                if(tabMode()&&!tabReady)return L"Connect the Chrome extension, then open LIVE. If you already installed it, reload its card in chrome://extensions.";
                return L"Capture is stopped. Start LIVE to check the audio signal.";
            case Signal::Muted:return L"Stream audio is muted. Click Unmute stream audio or press Ctrl + Shift + F9.";
            case Signal::Minimized:return L"Restore LIVE. Use the tray button to keep capture running.";
            case Signal::NoTab:return L"No Chrome tab is connected. Press Ctrl + Shift + Y in your movie tab. Check chrome://extensions/shortcuts if the shortcut is taken.";
            case Signal::TabBlocked:return tabReason;
            case Signal::NoGame:return L"Click Choose game and select a game window on the shared display.";
            case Signal::Scanning:return L"Waiting for Windows audio sessions. Click Scan now to refresh.";
            case Signal::Conflict:return gameMode()?L"The game has overlapping instances, windows on different screens or a separate helper process. ScreenRelay has muted it to avoid sharing unrelated audio.":L"Windows span displays or are minimized. Keep the app on the shared display only.";
            case Signal::NoSource:
                if(gameMode()){
                    const auto choices=gameChoices(source.handle);
                    return !choices.count(game)?L"Restore "+game+L" on the shared display.":game+L" has no eligible audio session. Play a sound in the game and check the Windows volume mixer.";
                }
                return tvOnly()?L"Open TV Chrome on the shared display and play audio.":L"No eligible app is playing audio. Check the shared display and the Always mute list.";
            case Signal::Connecting:return L"Waiting for sound. Start playback and check that your source is on the shared display.";
            case Signal::Quiet:return L"The source is connected but no recent audio was detected. Check playback and the volume in the selected tab or app.";
            case Signal::Present:return L"ScreenRelay detected audio recently. If your viewers hear silence, check the LIVE stream sound in Discord and the volume mixer in Windows.";
        }
        return {};
    }
    void diagnose(){
        auto note=diagnosis()+L"\n\nIn Discord, share Applications → ScreenRelay LIVE with sound enabled. The microphone is controlled separately.";
        MessageBoxW(main,note.c_str(),L"ScreenRelay   •   Why no audio?",MB_OK|MB_ICONINFORMATION);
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
        if(!options.valid(monitors[i].screen,monitors[i].work)){
            MessageBoxW(main,L"Check the capture rectangle in Video settings before starting.",L"ScreenRelay",MB_ICONWARNING);return;
        }
        if(gameMode() && !readGame()){
            MessageBoxW(main,L"Click Choose game or enter one game EXE name.",L"Game preset",MB_ICONINFORMATION);return;
        }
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
        if(gameMode())confirm+=L"Only audio from "+game+L" on the shared display will be included.\n\n";
        if(tabMode())confirm+=L"Press Ctrl + Shift + Y on the movie tab to share its audio.\n\n";
        if(tvOnly())confirm+=L"Viewers may hear all tabs in the separate TV Chrome profile.\n\n";
        confirm+=L"Start capture?";
        if((!tabMode()||dest.main||source.primary) && MessageBoxW(main,confirm.c_str(),L"ScreenRelay   •   Check audio output",
             MB_OKCANCEL|MB_ICONINFORMATION|(dest.main?MB_DEFBUTTON2:0))!=IDOK){changing=false;return;}
        changing=false;
        if(!IsWindow(main) || generation!=displayGeneration)return;
        const auto freshDisplays=enumerate();
        const auto freshOutputs=outputs();
        bool sameDisplay=freshDisplays.size()==monitors.size() &&
            std::count_if(freshDisplays.begin(),freshDisplays.end(),[&](const Display& d){
                return d.handle==source.handle && d.key==source.key && d.path==source.path &&
                    d.primary==source.primary && EqualRect(&d.screen,&source.screen) && EqualRect(&d.work,&source.work);
            })==1;
        bool sameOutput=std::count_if(freshOutputs.begin(),freshOutputs.end(),[&](const Output& d){
            return d.id==dest.id && d.main==dest.main;
        })==1;
        if(!main||displayGeneration!=generation)return;
        if(!sameDisplay||!sameOutput){
            load();warning=L"Devices changed. Check your display and output, then start again.";
            InvalidateRect(main,nullptr,FALSE);return;
        }
        auto other=std::find_if(monitors.begin(),monitors.end(),[&](const Display& d){return d.handle!=source.handle&&d.primary;});
        if(other==monitors.end()) other=std::find_if(monitors.begin(),monitors.end(),[&](const Display& d){return d.handle!=source.handle;});
        if(other==monitors.end()){load();return;}
        auto a=other->work; auto b=options.bounds(source.screen,source.work);
        double scale=std::min({1.0,(options.maxHeight*16./9.)/(b.right-b.left),double(options.maxHeight)/(b.bottom-b.top),
              (a.right-a.left-50.)/(b.right-b.left),(a.bottom-a.top-100.)/(b.bottom-b.top)});
        RECT q{0,0,LONG(scale*(b.right-b.left)),LONG(scale*(b.bottom-b.top))};
        AdjustWindowRectExForDpi(&q,liveStyle,FALSE,WS_EX_APPWINDOW,GetDpiForWindow(main));
        int w=q.right-q.left,h=q.bottom-q.top;
        int x=a.left+(a.right-a.left-w)/2, y=a.top+(a.bottom-a.top-h)/2;
        live=CreateWindowExW(WS_EX_APPWINDOW,previewClass,L"ScreenRelay LIVE",liveStyle,x,y,w,h,
                              nullptr,nullptr,instance,nullptr);
        if(!live) {stop(L"Could not open the LIVE window.");return;}
        ShowWindow(live,SW_SHOWNOACTIVATE);
        video.configure(options.cursor,options.hideTaskbar,options.crop);
        if(!video.start(live,source.handle)){stop(L"Windows could not capture this display.");return;}
        SetWindowPos(live,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        getBlocked(); warning.clear(); paused=false; scanStart=GetTickCount64();
        endpoint=dest.id;
        original=(!source.primary&&!dest.main&&monitors.size()==2)?quick::Preset{source.path,dest.id}:quick::Preset{};
        recovery.reset(GetTickCount64());
        tab.clear();tabReason.clear();tabError=false;
        if(gameMode())saveGame();
        startSound();
        for(HWND c:{screen,device,exclude,mode,gameField,videoButton})EnableWindow(c,FALSE);
        SetWindowTextW(refresh,L"Scan now");
        if(tabMode())EnableWindow(tvButton,FALSE);
        EnableWindow(mute,TRUE); SetWindowTextW(run,L"Stop");
        registered=!!RegisterHotKey(main,1,MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT,VK_F9);
        trayHotkey=!!RegisterHotKey(main,2,MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT,VK_F10);
        movieKey=!!RegisterHotKey(main,3,MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT,VK_F7);
        gameKey=!!RegisterHotKey(main,4,MOD_CONTROL|MOD_SHIFT|MOD_NOREPEAT,VK_F8);
        EnableWindow(trayButton,TRUE);trayStatus();
        if(!SetTimer(main,1,options.ms(),nullptr) || !SetTimer(main,2,90,nullptr)){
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
        if(movieKey)UnregisterHotKey(main,3);
        if(gameKey)UnregisterHotKey(main,4);
        movieKey=gameKey=false;
        bool reload=recovery.waiting;probing=false;
        recovery={}; original={};endpoint.clear();tabReason.clear();waitingReason.clear();tabError=false;
        bool inTray=tray.active();
        tray.forget();
        EnableWindow(trayButton,FALSE);trayStatus();
        registered=false;
        HWND old=live;live=nullptr;
        tab.clear(); silence(); audio.stop(); video.stop();
        if(old) DestroyWindow(old);
        tracker.stop(); plan={}; paused=false; scannerOK=false; identified=0;
        if(reload)load();
        if(!reload || !reason.empty())warning=std::move(reason);
        if((!warning.empty() && IsIconic(main)) || (inTray && !IsWindowVisible(main)))
            ShowWindow(main,SW_RESTORE);
        for(HWND c:{screen,device,refresh,exclude,mode,gameField,videoButton})EnableWindow(c,TRUE);
        SetWindowTextW(refresh,L"Refresh");
        selectMode();
        EnableWindow(mute,FALSE);
        SetWindowTextW(mute,L"Mute stream audio");
        InvalidateRect(main,nullptr,FALSE);
    }
    void toggle(){
        if(!live) return;
        paused=!paused;
        if(paused) {silence(); plan={};signalAt=0;}
        SetWindowTextW(mute,paused?L"Unmute stream audio":L"Mute stream audio");
        tray.update(paused||recovery.waiting);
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
            if(recovery.waiting){
                video.tick();
                if(video.failed())stop(L"Video is unavailable. Restart LIVE.");
                return;
            }
            if(audio.failed()){standby(audio.error());return;}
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
            video.tick();if(video.failed())standby(L"Display capture interrupted. Checking the original devices.");
        }else if(id==2){
            const auto now=GetTickCount64();
            if(tab.expire(now)){
                if(tabMode()&&!probing)audio.muteTab();
                tabError=false;tabReason.clear();
            }
            if(now>=recovery.next && (original.valid()||recovery.waiting))inspectDevices();
            if(!live||recovery.waiting)return;
            if(audio.peak()>0)signalAt=now;
            if(!tabMode()){
                auto s=tracker.latest(); scannerOK=s&&s->ok;
                if(!paused && !suspended() && scannerOK){
                    if(tvOnly()){
                        identified=tv.pid();
                        auto windows=windowsOn(source.handle,identified);
                        plan=relay::routeTV(*s,windows,GetCurrentProcessId(),blocked,identified);
                        if(identified && relay::below(*s,identified,GetCurrentProcessId())){
                            stop(L"Audio would be duplicated. Restart ScreenRelay separately from Chrome.");return;
                        }
                    }else if(gameMode())plan=relay::routeGame(*s,windowsOn(source.handle),GetCurrentProcessId(),game);
                    else if(indexOf(mode)==0) plan=relay::route(*s,windowsOn(source.handle),GetCurrentProcessId(),blocked);
                    else plan={};
                }else plan={};
                audio.update(std::vector<DWORD>(plan.roots.begin(),plan.roots.end()));
            }
            if(IsWindowVisible(main)&&!IsIconic(main)){
                auto region=rect(20,435,605,196);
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
        if((item->CtlID==C_MOVIE && tabMode())||(item->CtlID==C_GAME && gameMode()))bg=RGB(173,239,218);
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
        label(dc,!live?L"Ready":recovery.waiting?L"Reconnecting…":paused?L"Audio muted":L"Capturing",
              rect(401,15,218,40),bold,!live?white:(paused||recovery.waiting)?RGB(255,215,141):green,DT_RIGHT);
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
        }else if(gameMode()){
            label(dc,L"Game EXE",rect(36,306,134,29),bold,navy);
            label(dc,live?L"Only this app can send audio. Use Choose game to change it.":L"Choose a window on the shared display or type its EXE name.",rect(152,306,453,29),small,muted);
        }else{
            label(dc,L"Always mute",rect(36,306,154,29),bold,navy);
            label(dc,L"Separate EXE names with commas. Discord is excluded.",rect(182,306,425,29),small,muted);
        }
        colorRect(dc,rect(21,444,602,106),white,16);
        label(dc,L"Stream audio",rect(36,450,197,26),bold,navy);
        int level=paused?0:audio.peak();
        for(int k=0;k<32;++k) colorRect(dc,rect(257+11*k,459,8,11),
            level*32>100*k?(k>28?RGB(231,143,41):RGB(22,164,132)):RGB(221,230,238),3);
        Text sources=combine(plan.selected), detail=warning;
        bool problem=!warning.empty();
        if(!live && tabMode()) sources=tabReady?L"Open LIVE, then press Ctrl + Shift + Y on a Chrome tab.":L"The Chrome extension is built into ScreenRelay.";
        else if(!live && gameMode())sources=L"Only the selected game on the shared display will be heard.";
        else if(recovery.waiting)sources=L"Capture paused. Waiting for the original devices.";
        else if(!live && tv.pending()) sources=L"Opening TV Chrome…";
        else if(!live && tvOnly() && identified) sources=L"TV Chrome is open. Play a video and click Start.";
        else if(!live) sources=tvOnly()?L"Click TV Chrome and open a video in the new window.":L"Move an app to the shared display to include its audio.";
        else if(paused) sources=L"Stream audio is muted. Discord controls your mic separately.";
        else if(IsIconic(live)) sources=L"Restore ScreenRelay LIVE to resume.";
        else if(tabMode() && !tabReason.empty() && (tab.pid||tabError))sources=tabReason;
        else if(tabMode()) sources=!tab.pid?L"Press Ctrl + Shift + Y on the movie tab to share its audio.":
            !audio.live()?L"Tab selected. Keep it active on the shared display.":L"Chrome   ·   Sharing audio from one tab";
        else if(!scannerOK) sources=L"Looking for active audio sessions…";
        else if(tvOnly() && tv.pending()) sources=L"Opening TV Chrome on the selected display…";
        else if(tvOnly() && !identified) sources=L"Browser not found. Click TV Chrome.";
        else if(tvOnly() && sources.empty()) sources=L"Muted. Check the TV Chrome window on the shared display.";
        else if(gameMode()&&game.empty())sources=L"Click Choose game to select a running game.";
        else if(gameMode()&&sources.empty())sources=L"Waiting for "+game+L" on the shared display.";
        else if(sources.empty()) sources=L"No eligible apps are playing audio.";
        else if(!audio.live()) sources=L"Connecting   ·   "+sources;
        if(recovery.waiting){detail=waitingReason;problem=true;}
        else if(live){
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
                if(gameMode())detail=L"Multiple windows or processes. Close extra instances and retry.";
                else if(tvOnly()) detail=L"Keep one TV Chrome window on the TV. Other profiles are excluded.";
                else if(plan.mixed.count(L"chrome.exe")) detail=L"Chrome spans multiple displays. Use TV Chrome to isolate its audio.";
                else detail=L"Windows on different displays or minimized. Muted — "+combine(plan.mixed);
                problem=true;
            }else if(tvOnly() && !paused && !IsIconic(live) && scannerOK && !tv.pending() && plan.roots.empty()){
                detail=L"Your usual Chrome is excluded. Open or restore TV Chrome.";
            }else{
                detail=Text(video.status())+L"    •    Sources  ·  "+std::to_wstring(audio.live());
                if(registered) detail+=L"    •    Ctrl + Shift + F9   —   Toggle audio";
            }
        }else if(detail.empty() && tabMode()) detail=tabReady?L"Only the selected tab on the shared display sends audio.":L"Keep your Chrome profile and Windows audio settings as they are.";
        else if(detail.empty() && gameMode())detail=L"Move the game off this display to mute it. Other apps stay private.";
        else if(detail.empty()) detail=tvOnly()?L"All tabs in the separate TV Chrome profile may be heard.":L"Apps with windows on different displays are muted.";

        if(!live && warning.empty() && (options.crop.right||options.hideTaskbar))
            detail=L"Custom video area enabled. Check Video settings before sharing.";
        label(dc,sources,rect(36,478,576,31),normal,blue);
        label(dc,detail,rect(36,510,570,30),small,problem?red:muted);
        label(dc,L"Discord   →   Share Your Screen   →   Applications   →   ScreenRelay LIVE",
              rect(25,560,601,30),bold,navy);
        label(dc,!live?L"Start sharing LIVE in Discord before minimizing it.":
              trayHotkey?L"Ctrl + Shift + F10   •   Move LIVE to the tray or restore it":
                         L"After starting the stream in Discord, minimize LIVE.",
              rect(25,590,435,29),small,muted);
        BitBlt(dst,0,0,px(W),px(H),dc,0,0,SRCCOPY);
        SelectObject(dc,old); DeleteObject(bitmap); DeleteDC(dc); if(!target) EndPaint(main,&p);
    }
    void info(){
        MessageBoxW(main,
         L"Movie and Game keep LIVE open. Use Ctrl + Shift + F7 for Movie and Ctrl + Shift + F8 for Game. Click Choose game to select its EXE on the shared display. Why no audio? checks the current sound path.\n\n"
         L"1. Select the TV and an unused audio output for the stream. Keep your headphones as the Windows default.\n\n"
         L"2. Connect the extension once. Click Open LIVE. On the existing movie tab, press Ctrl + Shift + Y. No reload is needed. Check chrome://extensions/shortcuts if the shortcut is taken.\n\n"
         L"3. In Discord, share Applications → ScreenRelay LIVE with sound. Viewers see the shared area, including notifications. Once sharing starts, minimize LIVE. Click its tray icon to restore it if the picture freezes.\n\n"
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
        case WM_HOTKEY:
            if(wp==1)app.toggle();else if(wp==2)app.toggleTray();
            else if(wp==3)app.preset(session::Movie);else if(wp==4)app.preset(session::Game);
            return 0;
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
                    case C_TV: if(app.tabMode())app.extensionSetup();else if(app.gameMode())app.chooseGame();else app.openTV();break;
                    case C_MOVIE: app.preset(session::Movie);break;
                    case C_GAME: app.preset(session::Game);break;
                    case C_VIDEO: app.configureVideo();break;
                    case C_DIAG: app.diagnose();break;
                    case C_REFRESH: app.scanNow();break;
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
                if(app.live)app.standby(L"Display layout changed. Waiting for the original display and output.");
                else app.load();
            }return 0;
        case WM_DEVICECHANGE:
            if(app.recovery.waiting)app.standby(L"Checking the original devices…");
            else app.recovery.next=0;
            break;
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
