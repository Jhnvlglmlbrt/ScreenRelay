#include "quickstart.hpp"
#include <cassert>
#include <iostream>
using namespace quick;
int main(){
    std::vector<Device> d={{L"Xiaomi",true},{L"TV",false}};
    std::vector<Device> a={{L"HyperX",true},{L"Mi Monitor",false},{L"Mi TV",false}};
    Preset p{L"TV",L"Mi Monitor"};
    auto r=Preset::decode(p.encode());
    auto out=select(r,d,a);
    assert(out.screen==1&&out.output==1);
    std::swap(d[0],d[1]);std::swap(a[1],a[2]);
    out=select(r,d,a);assert(out.screen==0&&out.output==2);
    a[2].primary=true;assert(!select(r,d,a).ok());a[2].primary=false;
    a[2].id=L"Mi Monitor 2";assert(!select(r,d,a).ok());a[2].id=r.endpoint;
    d[0].primary=true;d[1].primary=false;assert(!select(r,d,a).ok());
    d[0].primary=false;d[1].primary=true;
    d[0].id=L"new";assert(!select(r,d,a).ok());d[0].id=L"TV";
    d.push_back({L"other",false});assert(!select(r,d,a).ok());d.pop_back();
    a.push_back({r.endpoint,false});assert(!select(r,d,a).ok());a.pop_back();
    for(auto raw:{L"",L"unknown",L"v1\nTV\n",L"v1\nTV",L"v1\n\nMi Monitor",L"v1\nTV\nMi Monitor\nother"})
        assert(!select(Preset::decode(raw),d,a).ok());
    Launch config{p,1920,1080,60,720,0,1,100,100,1234,856};
    auto data=config.encode();
    assert(Launch::decode(data).encode()==data);
    assert(Launch::decode(p.encode()).fits(2560,1440));
    assert(!Launch::decode(data).fits(1600,900));
    assert(Launch::decode(data).fits(1920,1080));
    assert(!Launch::decode(data.substr(0,11)).devices.valid());
    for(auto invalid:{L"v2\n0 0 30 1080 1 0 0 0 0 0 \nv1\nTV\nAudio",L"v2\n1920 1080 60 720 0 1 0 0 3000 800 \nv1\nTV\nAudio",
                      L"v2\n1920 1080 30 720 0 1 -500 0 1000 800 \nv1\nTV\nAudio",L"v2\n1920 1080 90 720 0 1 0 0 0 0 \nv1\nTV\nAudio"})
        assert(!Launch::decode(invalid).devices.valid());
    std::cout<<"Quick-start display and audio matching tests passed.\n";
}
