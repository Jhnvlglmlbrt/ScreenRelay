#pragma once
#include <cstdint>

// One acknowledged Chrome connection per presentation. A new user gesture
// (Hello) supersedes the previous host. Late audio from the old host is ignored.
struct TabSession {
    std::uint32_t pid=0;
    std::uint64_t last=0;
    void clear(){pid=0;last=0;}
    bool expire(std::uint64_t now){
        if(!pid||now-last<1200)return false;
        clear();
        return true;
    }
    bool accept(std::uint32_t from,bool hello,std::uint64_t now){
        expire(now);
        if(!from||(!hello&&pid!=from))return false;
        pid=from;last=now;
        return true;
    }
};
