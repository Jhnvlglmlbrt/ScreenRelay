#include "audio.hpp"
#include <iostream>
void sleepms(int ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
template<class F> void expect(F pred) {
    for(int t=0;t<250&&!pred();t++)sleepms(2);
    assert(pred());
}
void testTab(Audio& a) {
    const auto priorOpens = opens.load();
    a.start(L"port");
    a.muteTab();
    a.update({111}); // A tab session must never activate any process capture.
    sleepms(20);
    assert(!a.live() && !a.peak() && lastLevel==0 && opens==priorOpens);
    auto packet = [&](std::int16_t sample) {
        std::array<std::int16_t, 882*2> stereo;
        stereo.fill(sample);
        a.tab(stereo.data(), 882);
        stereo.fill(0); // The caller can immediately reuse its buffer.
    };
    auto hear = [&](std::int16_t sample) {
        // The synthetic audio clock runs five times faster than real time.
        bool received=false;
        for (int i=0; i<100 && !received; ++i) {
            packet(sample);
            sleepms(2);
            received = lastLevel==sample && a.peak()>0;
        }
        assert(received && a.live()==1 && !a.failed());
    };
    hear(16000);
    auto before = resets.load();
    a.muteTab();
    expect([&]{return resets>before && !a.live() && !a.peak() && lastLevel==0;});
    a.update({222});
    sleepms(20);
    assert(opens==priorOpens && !a.live());
    hear(-8000);
    before=resets.load();
    sleepms(120);
    assert(a.live()==1);
    expect([&]{return resets>before && !a.live() && !a.peak() && lastLevel==0;});
    a.update({333});
    hear(4000);
    before=resets.load();
    a.muteTab();
    hear(-12345);
    assert(resets>before && opens==priorOpens);
    a.tab(nullptr,882);
    expect([&]{return !a.live() && !a.peak() && lastLevel==0;});
    a.stop();
    // Starting another session permits the original PID mode again.
    a.start(L"port");
    a.update({444});
    expect([&]{return opens==priorOpens+1 && lastLevel==444;});
    a.stop();
}
int main() {
    Audio a;
    assert(!a.live()&&!a.peak()&&!a.failed());
    a.start(L"");
    expect([&]{return a.failed();});
    assert(!a.outputReady() && !a.error().empty());
    a.start(L"bad");expect([&]{return a.failed();});
    a.stop();
    a.start(L"port"); a.update({0,1234,100,100,200});
    expect([&]{return lastLevel==300 && a.live()==2;});
    assert(a.outputReady() && opens==2);
    a.update({100});
    expect([&]{return lastLevel==100 && a.live()==1;});
    assert(resets==1);
    a.update({}); expect([&]{return lastLevel==0 && !a.live()&&!a.peak();});
    a.update({999,200}); expect([&]{return !a.error().empty() && a.live()==1 && lastLevel==200;});
    sleepms(1100);
    assert(!a.live()&&!a.peak()&&!a.failed()&&a.error().empty()&&lastLevel==0);
    a.update({777}); expect([&]{return opens==5;});a.stop();
    a.start(L"port");a.update({400});
    expect([&]{return lastLevel==400;});
    sleepms(150);assert(lastLevel==400 && a.live()==1);
    testTab(a);
    a.start(L"port");a.update({400});
    expect([&]{return lastLevel==400;});
    unplug=true;
    expect([&]{return a.failed() && a.peak()==0;});
    a.stop();
    assert(!a.outputReady());
    for(auto& t:callbacks)t.join();
    std::cout << "Mock WASAPI lifecycle, filtering, PID removal, tab isolation, mute, async cancellation, timeout, failure tests passed\n";
}
