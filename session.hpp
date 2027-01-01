#pragma once
#include "quickstart.hpp"
#include <cstdint>

// A preset changes audio only. Movie owns a single Chrome connection and
// Game owns a single EXE. Neither may fall back to collecting every app.
namespace session {
enum Mode { Apps=0, Browser=1, Movie=2, Game=3 };
inline bool keepTab(int mode, std::uint32_t owner, std::uint32_t sender) {
    return mode==Movie || (mode==Game && owner && owner==sender);
}
inline bool tabPaused(int mode,bool muted,bool minimized,bool waiting) {
    return mode!=Movie || muted || minimized || waiting;
}
enum class Match { MissingDisplay, MissingOutput, WrongLayout, Unidentified, Ok };
struct Result {
    Match reason;
    int display=-1, endpoint=-1;
    bool ok() const { return reason==Match::Ok; }
    const wchar_t* message() const {
        switch(reason) {
        case Match::MissingDisplay:return L"Waiting for the original secondary display. Check Win + P and choose Extend.";
        case Match::MissingOutput:return L"Reconnect the original spare output. Keep headphones as the Windows default.";
        case Match::WrongLayout:return L"Restore the original two extended displays with the TV as the secondary display.";
        case Match::Unidentified:return L"Automatic recovery requires a secondary display and a separate output. Stop and reselect devices.";
        default:return L"Checking the display and output…";
        }
    }
};
inline Result identify(const quick::Preset& saved,const std::vector<quick::Device>& displays,
                       const std::vector<quick::Device>& outputs) {
    if(!saved.valid())return {Match::Unidentified};
    if(displays.size()<2)return {Match::MissingDisplay};
    if(displays.size()!=2 || displays[0].primary==displays[1].primary)return {Match::WrongLayout};
    auto found=quick::select(saved,displays,outputs);
    if(found.screen<0)return {Match::MissingDisplay};
    if(found.output<0)return {Match::MissingOutput};
    return {Match::Ok,found.screen,found.output};
}
// Require stable, consecutive observations. A transient reconnect, stale
// monitor handle, or changed resolution must never trigger immediate playback.
struct Recovery {
    bool waiting=false;
    std::uint64_t next=0;
    std::wstring candidate;
    void begin(std::uint64_t now){
        waiting=true;candidate.clear();next=now+450;
    }
    void reset(std::uint64_t now){
        waiting=false;candidate.clear();next=now+2000;
    }
    bool ready(std::uint64_t now,const std::wstring& signature) {
        if(!waiting || now<next)return false;
        next=now+850;
        const bool same=!signature.empty() && candidate==signature;
        candidate=signature;
        return same;
    }
};

enum class Signal { Waiting, Stopped, Muted, Minimized, NoTab, TabBlocked, NoGame,
                    Scanning, Conflict, NoSource, Connecting, Quiet, Present };
struct AudioStatus {
    bool live=false,waiting=false,muted=false,minimized=false,hasTab=false;
    bool tabBlocked=false,hasGame=false,scanning=false,mixed=false,eligible=false;
    bool connected=false,signal=false;
    int mode=Movie;
    Signal state() const{
        if(waiting)return Signal::Waiting;
        if(!live)return Signal::Stopped;
        if(muted)return Signal::Muted;
        if(minimized)return Signal::Minimized;
        if(mode==Movie){
            if(!hasTab)return Signal::NoTab;
            if(tabBlocked)return Signal::TabBlocked;
        }else{
            if(mode==Game&&!hasGame)return Signal::NoGame;
            if(scanning)return Signal::Scanning;
            if(!eligible)return mixed?Signal::Conflict:Signal::NoSource;
        }
        if(!connected)return Signal::Connecting;
        return signal?Signal::Present:Signal::Quiet;
    }
};
}
