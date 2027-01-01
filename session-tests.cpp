#include "session.hpp"
#include <cassert>
#include <iostream>
using namespace session;
int main(){
    quick::Preset p{L"TV path",L"monitor audio"};
    std::vector<quick::Device> d={{L"TV path",false},{L"desk",true}};
    std::vector<quick::Device> a={{L"monitor audio",false},{L"phones",true}};
    assert(identify(p,d,a).ok());
    assert(identify(p,{},a).reason==Match::MissingDisplay);
    assert(identify({},d,a).reason==Match::Unidentified);
    std::swap(d[0],d[1]);std::swap(a[0],a[1]);
    assert(identify(p,d,a).display==1 && identify(p,d,a).endpoint==1);
    a[1].primary=true;assert(identify(p,d,a).reason==Match::MissingOutput);
    a[1].primary=false;d[1].id=L"other TV";assert(!identify(p,d,a).ok());
    d[1].id=L"TV path";d.push_back({L"projector",false});assert(!identify(p,d,a).ok());
    d.pop_back();std::swap(d[0].primary,d[1].primary);assert(!identify(p,d,a).ok());
    Recovery r;r.begin(100);
    assert(!r.ready(101,L"x"));assert(!r.ready(570,L"x"));assert(!r.ready(910,L"x"));
    assert(!r.ready(1600,L""));assert(!r.ready(2600,L"y"));assert(!r.ready(3600,L"x"));
    assert(r.ready(4500,L"x"));r.reset(4500);assert(!r.waiting && !r.ready(9000,L"x"));
    r.begin(10000);assert(!r.ready(11000,L"x"));r.begin(11100);
    assert(!r.ready(12000,L"x"));assert(r.ready(13000,L"x"));
    assert(keepTab(Movie,0,9));assert(keepTab(Game,9,9));
    assert(!keepTab(Game,9,8)&&!keepTab(Game,0,8)&&!keepTab(Apps,9,9));
    assert(tabPaused(Game,false,false,false));assert(tabPaused(Movie,false,false,true));
    assert(tabPaused(Movie,true,false,false));assert(!tabPaused(Movie,false,false,false));
    AudioStatus s;assert(s.state()==Signal::Stopped);
    s.live=true;assert(s.state()==Signal::NoTab);
    s.hasTab=true;s.tabBlocked=true;assert(s.state()==Signal::TabBlocked);
    s.mode=Game;assert(s.state()==Signal::NoGame);
    s.hasGame=true;s.scanning=true;assert(s.state()==Signal::Scanning);
    s.scanning=false;assert(s.state()==Signal::NoSource);
    s.mixed=true;assert(s.state()==Signal::Conflict);
    s.eligible=true;assert(s.state()==Signal::Connecting);
    s.connected=true;assert(s.state()==Signal::Quiet);
    s.signal=true;assert(s.state()==Signal::Present);
    s.minimized=true;assert(s.state()==Signal::Minimized);
    s.muted=true;assert(s.state()==Signal::Muted);
    s.waiting=true;assert(s.state()==Signal::Waiting);
    std::cout<<"Preset isolation, diagnostic states and display recovery tests passed.\n";
}
