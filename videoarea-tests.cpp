#ifdef NDEBUG
#undef NDEBUG
#endif
#include "videoarea.hpp"
#include <cassert>
#include <cstdio>

int main() {
    using namespace videoarea;
    const Rect screen{-1920,-240,0,840}, work{-1872,-240,0,800};
    const Rect region{20,10,960,1060};
    assert(select(screen,work,false,{}) == screen);
    assert(select(screen,work,true,{}) == work);
    assert((select(screen,work,false,region) == Rect{-1900,-230,-960,820}));
    assert((select(screen,work,true,region) == Rect{-1872,-230,-960,800}));
    assert((select(screen,work,true,{48,0,49,1}) == Rect{-1872,-240,-1871,-239}));
    assert((select(screen,work,false,{1919,1079,1920,1080}) == Rect{-1,839,0,840}));
    assert((select({1920,20,3840,1100},{1920,60,3800,1100},true,{10,0,1920,100})
           == Rect{1930,60,3800,120}));
    // Do not leak a full image when a resolution changes or a selection is empty.
    assert(!select({0,0,1280,720},{},false,region).valid());
    assert(!select(screen,work,true,{0,0,48,100}).valid());
    assert(!select(screen,work,true,{20,1040,960,1080}).valid());
    assert(!select(screen,{},true,{}).valid());
    assert(!select(screen,{-2000,0,0,800},true,{}).valid());
    assert(!select({INT32_MIN,0,INT32_MAX,200},{},false,{}).valid());
    assert(!select({},{},false,{}).valid());
    const Rect invalid[] = {{10,10,2,20},{1,1,1,10},{2,3,7,3},{-1,0,2,2},
                            {0,-1,2,2},{0,0,1921,500},{0,0,1920,1081}};
    for (auto r : invalid) assert(!select(screen,work,false,r).valid());
    // Enumerate placements on a small monitor, including each out-of-bounds edge.
    const Rect physical{-7,-2,3,6}, usable{-6,0,1,5};
    for (int l=-1;l<=11;l++) for (int t=-1;t<=9;t++)
    for (int r=-1;r<=11;r++) for (int b=-1;b<=9;b++) {
        const Rect crop{l,t,r,b};
        if (crop == Rect{}) continue;
        const Rect result = select(physical,usable,true,crop);
        if (!result.valid()) continue;
        assert(contains(physical,result) && contains(usable,result));
        assert(contains({l-7,t-2,r-7,b-2},result));
    }
    std::puts("Video area tests passed.");
}
