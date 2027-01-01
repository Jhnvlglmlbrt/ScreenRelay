#include "tabhost.cpp"
#include <iostream>
#include "tabsession.hpp"
using namespace tabhost;
std::string pcm;
int SendMessageTimeoutW(HWND,UINT message,WPARAM sender,LPARAM data,UINT flags,UINT timeout,DWORD_PTR* reply) {
    assert(message==WM_COPYDATA && sender==555 && flags && timeout);
    if(needTimeout) return 0;
    Request r{};
    selfPid=600;assert(parse(sender,data,r)); selfPid=555;
    actions.push_back(static_cast<int>(r.action));
    switch(r.action){
        case Action::Pcm:
            assert(std::memcmp(r.samples,pcm.data(),pcm.size())==0);
            *reply=2;break;
        case Action::Hello:*reply=1;break;
        case Action::Poll:*reply=2;break;
        case Action::Mute:*reply=3;break;
        case Action::End:*reply=0;break;
    }
    return 1;
}
std::string frame(std::string text){
    uint32_t length=text.size();
    return std::string(reinterpret_cast<char*>(&length),4)+text;
}
std::string quoted(std::string text){return frame("\""+text+"\"");}
static void reset(){
    actions.clear();outpipe.clear();inpipe.clear();needTimeout=pipeBroken=false;
    wrongSession=false;validOrigin=true;arguments=2;selfPid=555;guiPid=600;
}
int main(){
    TabSession client;
    assert(!client.accept(77,false,0));
    assert(client.accept(77,true,0));
    assert(client.accept(77,false,500));
    assert(!client.accept(99,false,510));
    assert(client.accept(99,true,550));
    assert(!client.accept(77,false,555));
    assert(!client.expire(1749));
    assert(client.expire(1750));
    assert(!client.accept(99,false,1751));
    client.clear();
    assert(!client.accept(0,true,1800));
    origin=tabOrigin;
    std::string encoded;
    const char* alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for(int i=0;i<3528;++i)pcm+=char((i*37+71)&255);
    for(int i=0;i<3528;i+=3){
        uint32_t v=(uint8_t(pcm[i])<<16)+(uint8_t(pcm[i+1])<<8)+uint8_t(pcm[i+2]);
        for(int shift=18;shift>=0;shift-=6)encoded+=alphabet[(v>>shift)&63];
    }
    const auto hello=quoted("HELLO"),poll=quoted("POLL"),mute=quoted("MUTE"),stop=quoted("STOP"),primary=quoted("PRIMARY"),secondary=quoted("SECONDARY"),paused=quoted("PAUSED"),sound=quoted(encoded);
    reset();arguments=1;assert(runIfHost()==-1);
    reset();validOrigin=false;assert(runIfHost()==1);
    reset();arguments=3;inpipe=hello+poll+mute+sound+sound;
    assert(runIfHost()==0);assert(outpipe==primary+secondary+paused+secondary+secondary);
    assert(actions==std::vector<int>({0,1,2,3,3,4}));
    for(auto invalid:{std::string(),std::string("END"),std::string("POLL "),std::string("HEllo"),std::string(4704,'!'),std::string(4704,'='),std::string(4704,'\0'),std::string(4703,'A')}){
        reset();inpipe=hello+quoted(invalid);assert(runIfHost()==3);
        assert(outpipe==primary+stop && actions==std::vector<int>({0,4}));
    }
    reset();inpipe=frame("HELLO");assert(runIfHost()==3&&outpipe==stop);
    reset();inpipe=hello+sound.substr(0,200);assert(runIfHost()==3&&outpipe==primary+stop);
    reset();inpipe=hello+std::string(4,char(255));assert(runIfHost()==3&&outpipe==primary+stop);
    reset();inpipe=sound;assert(!runIfHost()&&outpipe==stop&&actions.empty());
    reset();inpipe=hello;guiPid=otherPid;assert(!runIfHost()&&outpipe==stop&&actions.empty());
    reset();inpipe=hello;wrongSession=true;assert(!runIfHost()&&outpipe==stop&&actions.empty());
    reset();inpipe=hello;needTimeout=true;assert(!runIfHost()&&outpipe==stop);
    reset();inpipe=hello;pipeBroken=true;assert(runIfHost()==4&&actions==std::vector<int>({0,4}));
    reset();Request r{Action::Hello,{}},res{};COPYDATASTRUCT packet{wireTag,4,&r};
    auto data=reinterpret_cast<LPARAM>(&packet);assert(!parse(555,data,res));assert(!parse(otherPid,data,res));
    assert(!parse(600,0,res));assert(!parse(1,data,res));assert(!parse(600+(1ull<<32),data,res));
    packet.dwData=0;assert(!parse(600,data,res));packet.dwData=wireTag;
    packet.cbData=0;assert(!parse(600,data,res));packet.cbData=sizeof(Request);assert(!parse(600,data,res));
    r.action=Action::Pcm;packet.cbData=4;assert(!parse(600,data,res));
    r.action=static_cast<Action>(63);assert(!parse(600,data,res));
    std::cout<<"Tab host framing, integrity and disconnect tests passed\n";
}
