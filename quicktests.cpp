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
    std::cout<<"Quick-start display and audio matching tests passed.\n";
}
