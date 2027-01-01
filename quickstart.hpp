#pragma once
#include <string>
#include <vector>
#include <sstream>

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
// Screen coordinates are tied to the same hardware and pixel dimensions.
struct Launch {
    Preset devices;
    int width=0,height=0,fps=30,limit=1080,cursor=1,workOnly=0;
    int left=0,top=0,right=0,bottom=0;
    bool valid() const {
        if(!devices.valid()||width<64||height<64||width>99999||height>99999||
           (fps!=15&&fps!=30&&fps!=60)||(limit!=720&&limit!=1080&&limit!=1440)||
           (cursor!=0&&cursor!=1)||(workOnly!=0&&workOnly!=1))return false;
        if(!left&&!top&&!right&&!bottom)return true;
        return left>=0 && top>=0 && left<right && top<bottom &&
               right<=width && bottom<=height && right-left>=64 && bottom-top>=64;
    }
    bool fits(int w,int h) const {
        if(!width&&!height)return devices.valid(); // original full-screen preset
        return valid() && (!right || (w==width && h==height));
    }
    Text encode() const {
        if(!valid())return {};
        Text out=L"v2\n";
        for(auto v:{width,height,fps,limit,cursor,workOnly,left,top,right,bottom})
            out+=std::to_wstring(v)+L" ";
        return out+L"\n"+devices.encode();
    }
    static Launch decode(const Text& value){
        Launch p;
        if(value.compare(0,3,L"v1\n")==0){p.devices=Preset::decode(value);return p;}
        if(value.compare(0,3,L"v2\n")!=0)return {};
        auto pos=value.find(L'\n',3);
        if(pos==Text::npos)return {};
        p.devices=Preset::decode(value.substr(pos+1));
        std::wistringstream input(value.substr(3,pos-3));
        if(!(input>>p.width>>p.height>>p.fps>>p.limit>>p.cursor>>p.workOnly
                 >>p.left>>p.top>>p.right>>p.bottom) || !p.valid() || p.encode()!=value)return {};
        return p;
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
