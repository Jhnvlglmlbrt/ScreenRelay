// Acceptance tests for the real LiveTray implementation against a scripted
// desktop. These check the calls made to Windows, not Discord's capture path.
#include "tray.cpp"
#include <iostream>

namespace {
using namespace fake;
using T = LiveTray;

bool enter(T& t,bool edge=false,bool muted=false){
    return t.enter(panel,preview,image,shared,muted,edge);
}
WPARAM pack(int low,int high){
    return std::uint16_t(low) | (WPARAM(std::uint16_t(high))<<16);
}
bool normalPosition(){return EqualRect(&s.window,&original);}
void checkLive(){
    assert(s.visible && !s.iconic && !s.liveShows);
    assert(s.window.right-s.window.left==1280 && s.window.bottom-s.window.top==720);
}
void checkRestored(const T& t){
    assert(!t.active() && !t.atEdge() && !s.cloak && !s.hasIcon);
    assert(normalPosition() && s.button && s.foreground==preview);
    checkLive();
}

void composedAndRestart(){
    s={}; T t;
    assert(t.shellRestarted(true) && t.restore());
    t.update(true);
    assert(!s.iconAdds && !s.iconChanges && t.callback(0,pack(NIN_SELECT,1),false)==T::Nothing);
    assert(enter(t));
    checkLive();
    assert(t.active() && !t.atEdge() && s.cloak && s.saves==1 && !s.moves && normalPosition());
    assert(!s.panelVisible && !s.button && s.hasIcon && s.callback==T::notify);
    assert(!enter(t) && s.iconAdds==1);
    auto normalTip=s.tip;
    assert(normalTip.find(L"LIVE")!=std::wstring::npos);
    t.update(true);
    auto mutedTip=s.tip;
    assert(mutedTip!=normalTip && mutedTip.find(L"muted")!=std::wstring::npos);
    t.update(false);
    assert(s.iconChanges==2 && s.tip==normalTip);
    s.hasIcon=false; s.button=true; // Explorer lost both icon and tab state.
    assert(t.shellRestarted(true));
    assert(s.hasIcon && s.iconAdds==2 && s.tip==mutedTip && !s.button && s.buttonDeletes==2);
    checkLive();
    s.disableDwm=false;
    assert(!t.restore() && t.active() && s.hasIcon && s.cloak);
    s.disableDwm=true;
    assert(t.restore());
    checkRestored(t);
    assert(s.iconDeletes==1 && s.buttonAdds==1 && s.placements==0);
    t.forget(); assert(t.restore() && s.iconDeletes==1);
}

void edgeAndFallback(){
    for(bool explicitEdge : {true,false}){
        s={}; T t;
        s.enableDwm=explicitEdge; // Normal mode must use parking on DWM failure.
        assert(enter(t,explicitEdge,true));
        assert(t.active() && t.atEdge() && !s.cloak && s.dwmCalls==int(!explicitEdge));
        assert(s.moves==1 && s.hasIcon && !s.panelVisible && !s.button);
        // Right-hand screen is shared, so the preview must use the left edge.
        assert(s.window.right==2 && s.window.top==1078 && s.window.left<0);
        checkLive();
        s.choice=T::Alternate;
        assert(t.callback(0,pack(WM_CONTEXTMENU,1),false)==T::Alternate);
        assert(s.labels[3]==L"Use standard tray mode");
        s.restoreOK=false;
        assert(!t.restore() && t.atEdge() && s.hasIcon && !normalPosition());
        s.restoreOK=true;
        assert(t.restore() && s.placements==2);
        checkRestored(t);
    }
}

void failures(){
    // No failure may remove the control panel or strand the capture in a
    // different position if Windows accepts the original placement.
    for(int failure=0;failure<8;++failure){
        s={};T t;
        s.enableDwm=false;
        switch(failure){
        case 0:s.saveOK=false;break;
        case 1:s.iconOK=false;break;
        case 2:s.current=shared;break;
        case 3:s.current=nullptr;break;
        case 4:s.hasSource=false;break;
        case 5:s.moveOK=false;break;
        case 6:s.externalClamp=true;break;
        case 7:s.current=image;break; // Unknown monitor absent from enumeration.
        }
        assert(!enter(t));
        assert(!t.active() && s.panelVisible && s.button && !s.hasIcon && normalPosition());
        if(failure<=1)assert(!s.dwmCalls && !s.moves);
        if(failure==6)assert(s.placements==1);
        checkLive();
    }
    s={}; T t;
    assert(!t.enter(nullptr,preview,image,shared,false,false));
    s.iconic=true; assert(!enter(t));
    s.iconic=false; s.visible=false; assert(!enter(t));
    assert(!s.saves && !s.iconAdds);
    s={}; assert(enter(t));
    s.hasIcon=false; s.iconOK=false;
    assert(!t.shellRestarted(false));
    assert(t.restore());checkRestored(t);
    s={};s.hasTaskbar=false;
    assert(enter(t) && s.cloak && t.restore());checkRestored(t);
}

void shellMinimization(){
    for(bool edge:{false,true}){
        s={};T t;
        assert(enter(t,edge));
        assert(t.recoverMinimized() && !s.liveShows);
        s.iconic=true; // An external shell command, not LiveTray.
        assert(t.recoverMinimized()==!edge);
        assert(!s.iconic && s.liveShows==1 && !s.foreground && s.hasIcon);
        if(!edge)assert(s.cloak && s.dwmCalls==2 && !s.button);
        assert(t.restore() && normalPosition());
    }
    s={};T t;
    assert(enter(t));s.iconic=true;s.recoverOK=false;
    assert(!t.recoverMinimized() && t.active());
    s.recoverOK=true;s.enableDwm=false;
    assert(!t.recoverMinimized() && t.active() && t.restore());
}

T* during=nullptr;
void commands(){
    s={};T t;
    assert(enter(t));
    for(auto message : {NIN_SELECT,NIN_KEYSELECT,WM_LBUTTONUP}){
        assert(t.callback(0,pack(message,1),false)==T::Open);
        assert(t.callback(1,pack(message,2),false)==T::Nothing);
    }
    assert(t.callback(0,pack(WM_RBUTTONUP,1),false)==T::Nothing && !s.menuOpens);
    for(UINT command=0;command<=T::Exit+1;++command){
        s.choice=command;
        auto action=t.callback(pack(-480,-190),pack(WM_CONTEXTMENU,1),false);
        assert(action==(command<=T::Exit?T::Command(command):T::Nothing));
        assert(s.popup.x==-480 && s.popup.y==-190 && s.defaultItem==T::Open);
        assert(s.menuDestroys==s.menuOpens);
        assert(s.commands==std::vector<UINT>({T::Open,T::Settings,T::Audio,T::Alternate,0,T::Movie,T::Game,T::Diagnose,T::Scan,0,T::Stop,T::Exit}));
        assert(s.labels==std::vector<std::wstring>({L"Show LIVE",L"Settings",L"Mute stream audio",
            L"Move off-screen",L"",L"Movie preset",L"Game preset",L"Why no audio?",L"Scan now",L"",L"Stop sharing",L"Exit ScreenRelay"}));
    }
    s.choice=T::Audio;
    assert(t.callback(pack(-1,-1),pack(WM_CONTEXTMENU,1),true)==T::Audio);
    assert(s.popup.x==s.cursor.x && s.popup.y==s.cursor.y && s.labels[2]==L"Unmute stream audio");
    s.hasMenu=false;
    assert(t.callback(0,pack(WM_CONTEXTMENU,1),false)==T::Nothing);
    s.hasMenu=true;
    during=&t;s.duringMenu=[](){during->forget();};
    assert(t.callback(0,pack(WM_CONTEXTMENU,1),false)==T::Nothing);
    assert(s.menuOpens==s.menuDestroys && !t.active() && !s.hasIcon);
    // Fallback when Explorer rejects NOTIFYICON_VERSION_4 uses the legacy layout.
    s={};s.v4=false;
    assert(enter(t));
    assert(t.callback(1,WM_LBUTTONUP,false)==T::Open);
    assert(t.callback(2,WM_LBUTTONUP,false)==T::Nothing);
    s.choice=T::Stop;
    assert(t.callback(1,WM_RBUTTONUP,false)==T::Stop);
    assert(s.popup.x==s.cursor.x && s.popup.y==s.cursor.y);
    assert(t.restore());checkRestored(t);
}
}

int main(){
    composedAndRestart();
    edgeAndFallback();
    failures();
    shellMinimization();
    commands();
    std::cout<<"Tray visibility, placement, restart, recovery and command tests passed\n";
}
