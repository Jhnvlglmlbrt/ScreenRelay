#pragma once
#include <string>
#include <vector>

// The Win32 device path is stable across display-number changes. Never pick
// a similarly named replacement for unattended local preview.
namespace quick {
using Text=std::wstring;
struct Preset {
    Text display, endpoint;
    bool valid() const {
        return !display.empty() && !endpoint.empty() &&
            display.find(L'\n')==Text::npos && endpoint.find(L'\n')==Text::npos &&
            display.find(L'\0')==Text::npos && endpoint.find(L'\0')==Text::npos;
    }
    Text encode() const { return valid()?L"v1\n"+display+L"\n"+endpoint:Text{}; }
    static Preset decode(const Text& value) {
        if(value.compare(0,3,L"v1\n")!=0)return {};
        auto pos=value.find(L'\n',3);
        if(pos==Text::npos)return {};
        Preset p{value.substr(3,pos-3),value.substr(pos+1)};
        return p.valid()?p:Preset{};
    }
};
struct Device {Text id; bool primary;};
struct Selection {
    int screen=-1, output=-1;
    bool ok() const {return screen>=0 && output>=0;}
};
inline int match(const std::vector<Device>& values,const Text& id) {
    int pick=-1;
    for(int i=0;i<int(values.size());i++) {
        if(values[i].id!=id) continue;
        if(pick!=-1 || values[i].primary)return -1;
        pick=i;
    }
    return pick;
}
inline Selection select(const Preset& p,const std::vector<Device>& screens,
                        const std::vector<Device>& audio) {
    if(!p.valid()||screens.size()!=2||screens[0].primary==screens[1].primary)return {};
    return {match(screens,p.display),match(audio,p.endpoint)};
}
}
