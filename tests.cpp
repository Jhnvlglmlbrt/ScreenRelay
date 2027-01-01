// Portable regression tests. Run with C++17, independently of the Windows app.
#include "mix.hpp"
#include "routing.hpp"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <random>
#include <vector>

namespace {
using namespace relay;
constexpr auto target = Location::target;
constexpr auto other = Location::elsewhere;
constexpr auto hidden = Location::offscreen;
constexpr Pid self = 900;

void check(bool pass, const char* message, int line) {
    if (!pass) {
        std::cerr << "tests.cpp:" << line << ": " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

void testRouting() {
    Snapshot s;
    s.procs = {{10, {0, L"player.exe"}}, {20, {0, L"game.exe"}},
               {30, {0, L"music.exe"}}, {self, {0, L"renamed-relay.exe"}}};
    s.playing = {10, 20, 30, self, 999};
    std::vector<Window> w{{10, target}, {20, other}, {30, hidden}, {self, target},
                          {999, target}, {10, target}};
    const Plan player{{10}, {L"player.exe"}, {}};
    CHECK(route(s, w, self) == Plan{}); // No reliable snapshot yet.
    s.ok = true;
    CHECK(route(s, w, self) == player);
    CHECK(route(s, {}, self) == Plan{});
    CHECK(route(s, w, self, {lower(L"Player.EXE")}) == Plan{});
    w[1].location = target;
    const Plan both{{10, 20}, {L"player.exe", L"game.exe"}, {}};
    CHECK(route(s, w, self) == both);
    std::reverse(w.begin(), w.end());
    CHECK(route(s, w, self) == both);
    s.playing.clear();
    CHECK(route(s, w, self) == Plan{});

    Pid key = 100;
    for (auto name : {L"", L"DiScOrD.exe", L"DiscordPTB.exe", L"DiscordCanary.exe",
                      L"Vesktop.exe", L"WebCord.exe", L"LegCord.exe", L"ScreenRelay.exe",
                      L"Explorer.exe", L"svchost.exe", L"AudioDG.exe", L"dwm.exe"}) {
        s.procs.emplace(key, Process{0, lower(name)});
        s.playing.insert(key);
        w.push_back({key++, target});
    }
    for (Pid p = 0; p <= 4; ++p) {
        s.procs.emplace(p, Process{0, L"reserved.exe"});
        s.playing.insert(p);
        w.push_back({p, target});
    }
    CHECK(route(s, w, self) == Plan{});
}

void testWindowsAndTrees() {
    constexpr auto browser = L"browser.exe";
    Snapshot s;
    s.ok = true;
    s.procs = {{40, {0, browser}}, {41, {40, browser}}, {42, {41, browser}},
               {43, {40, browser}}, {50, {0, browser}}, {51, {50, browser}}};
    s.playing = {42, 51};
    std::vector<Window> w{{40, target}};
    const Plan child{{42}, {browser}, {}};
    const Plan mixed{{}, {}, {browser}};
    CHECK(route(s, w, self) == child); // An unrelated instance has the same name.
    CHECK(route(s, w, self, {browser}) == Plan{});
    for (Pid pid : {40u, 50u}) {
        for (auto loc : {other, hidden}) {
            w.push_back({pid, loc});
            CHECK(route(s, w, self) == mixed);
            w.pop_back();
        }
    }
    s.playing = {40, 41, 42, 43};
    const Plan parent{{40}, {browser}, {}};
    CHECK(route(s, w, self) == parent); // No doubled browser subprocess audio.
    s.playing.erase(40);
    const Plan siblings{{41, 43}, {browser}, {}};
    CHECK(route(s, w, self) == siblings);
    s.playing = {42};
    s.procs[41].name = L"helper.exe";
    CHECK(route(s, w, self) == Plan{}); // A different executable breaks attribution.
    s.procs[41] = {42, browser};
    CHECK(route(s, w, self) == Plan{}); // Inconsistent parent IDs must terminate.
    s.procs.erase(41);
    CHECK(route(s, w, self) == Plan{});
}

void testDescendants() {
    Snapshot s;
    s.ok = true;
    s.procs = {{60, {0, L"launcher.exe"}}, {61, {60, L"helper.exe"}},
               {62, {61, L"game.exe"}}};
    s.playing = {60, 62};
    std::vector<Window> w{{60, target}, {62, other}};
    CHECK(route(s, w, self) == Plan{});
    w.back().location = target;
    const Plan game{{62}, {L"game.exe"}, {}};
    CHECK(route(s, w, self) == game);
    CHECK(route(s, w, self, {L"game.exe"}) == Plan{});
    w.pop_back();
    CHECK(route(s, w, self) == Plan{}); // Background child could leak via its parent.
    s.playing = {60};
    CHECK(route(s, w, self, {L"game.exe"}) == Plan{});
    for (auto loc : {target, other, hidden}) {
        w.push_back({62, loc});
        CHECK(route(s, w, self) == Plan{}); // Child can start playing between scans.
        w.pop_back();
    }
    for (auto name : {L"discordcanary.exe", L"vesktop.exe", L"explorer.exe"}) {
        s.procs[62].name = name;
        CHECK(route(s, w, self) == Plan{});
    }
    s.procs.erase(62);
    s.procs[self] = {61, L"renamed-relay.exe"};
    CHECK(route(s, w, self) == Plan{}); // Never capture the relay via its parent.
    s.procs.erase(self);
    s.procs[61].name = L"launcher.exe";
    w.push_back({61, target});
    const Plan launcher{{60}, {L"launcher.exe"}, {}};
    CHECK(route(s, w, self) == launcher);
}

void testGameNames() {
    CHECK(gameName(L"  R5APEX.EXE  ") == L"r5apex.exe");
    CHECK(gameName(L"\tDeadlock ") == L"deadlock.exe");
    CHECK(gameName(L"Half Life 2") == L"half life 2.exe");
    CHECK(gameName(L"Game-Win64_Shipping") == L"game-win64_shipping.exe");
    CHECK(gameName(L"game.v2.exe") == L"game.v2.exe");
    CHECK(gameName(Name(251,L'a')).size() == 255);
    CHECK(gameName(Name(252,L'a')).empty());
    CHECK(gameName(Name(L"game\0other",10)).empty());
    for (auto input : {L"", L" \t", L".exe", L".", L"..", L"...", L"---",
                       L"game.exe.exe", L"game .exe", L"game.dll", L"game.exe app.exe",
                       L"game,app", L"game;app", L"game|app", L"game\napp", L"game.exe\r\n",
                       L"C:\\Games\\game.exe", L"folder/game", L"*.exe", L"ga?e", L"\"game\"",
                       L"unknown", L"UNKNOWN.EXE", L"неизвестно", L"None", L"nul", L"com1",
                       L"Discord", L"DiscordCanary.EXE", L"LegCord", L"explorer", L"screenrelay",
                       L"chrome.exe", L"Firefox", L"Browser", L"Opera", L"operaGX", L"Brave",
                       L"chromium", L"msedge", L"msedgewebview2.exe", L"Vivaldi", L"zen.exe"})
        CHECK(gameName(input).empty());
}

void testGameRouting() {
    Snapshot s;
    s.procs = {{10, {0, L"steam.exe"}}, {11, {10, L"R5Apex.exe"}},
               {12, {10, L"other.exe"}}, {20, {0, L"chrome.exe"}},
               {21, {20, L"chrome.exe"}}, {30, {0, L"discord.exe"}},
               {40, {0, L"music.exe"}}, {self, {0, L"screenrelay.exe"}}};
    s.playing = {10, 11, 12, 21, 30, 40, self};
    std::vector<Window> w{{10, target}, {11, target}, {12, target}, {20, target},
                          {30, target}, {40, other}, {self, target}};
    const Name game=L"r5apex.exe";
    const Plan only{{11}, {game}, {}}, mixed{{}, {}, {game}};
    CHECK(routeGame(s, w, self, game) == Plan{});
    s.ok = true;
    CHECK(routeGame(s, w, self, L" R5apex ") == only);
    CHECK(routeGame(s, {}, self, game) == Plan{});
    for (auto bad : {L"", L"r5apex,other", L"r5apex*", L"apex", L"missing.exe",
                     L"Discord", L"chrome.exe", L"screenrelay", L"*.exe"})
        CHECK(routeGame(s, w, self, bad) == Plan{});
    s.playing.erase(11);
    CHECK(routeGame(s, w, self, game) == Plan{});
    s.playing.insert(11);
    for (auto loc : {other, hidden}) {
        w[1].location = loc;
        CHECK(routeGame(s, w, self, game) == Plan{});
        w.push_back({11, target});
        CHECK(routeGame(s, w, self, game) == mixed);
        w.pop_back();
    }
    w[1].location = target;
    w.push_back({11, target});
    CHECK(routeGame(s, w, self, game) == only);
    s.procs[13] = {10, game};
    w.push_back({13, target}); // Same launcher, different game instances.
    CHECK(routeGame(s, w, self, game) == mixed);
    w.back().location = other;
    CHECK(routeGame(s, w, self, game) == mixed);
    w.pop_back();
    s.playing.insert(13);
    CHECK(routeGame(s, w, self, game) == mixed);
    s.playing.erase(13);
    CHECK(routeGame(s, w, self, game) == only);
}

void testGameTrees() {
    const Name game=L"game.exe";
    const Plan root{{100}, {game}, {}}, siblings{{101, 103}, {game}, {}},
               mixed{{}, {}, {game}};
    Snapshot s;
    s.ok=true;
    s.procs={{100, {0, game}}, {101, {100, game}}, {102, {101, game}},
             {103, {100, game}}, {self, {0, L"renamed.exe"}}};
    s.playing={100, 101, 102, 103};
    std::vector<Window> w{{100, target}, {101, target}};
    CHECK(routeGame(s, w, self, game) == root);
    s.playing.erase(100);
    CHECK(routeGame(s, w, self, game) == siblings);
    w[1].location=hidden;
    CHECK(routeGame(s, w, self, game) == mixed);
    w[1].location=target;
    for (auto foreign : {L"chrome.exe", L"discord.exe", L"music.exe", L"helper.exe", L""}) {
        s.procs[150]={102, foreign};
        CHECK(routeGame(s, w, self, game) == mixed); // Even a silent descendant.
        s.playing.insert(150);
        CHECK(routeGame(s, w, self, game) == mixed);
        s.playing.erase(150);
    }
    s.procs[150].parent=100; // Neither captured sibling owns this process.
    CHECK(routeGame(s, w, self, game) == siblings);
    s.playing.insert(100);
    CHECK(routeGame(s, w, self, game) == mixed);
    s.procs.erase(150);
    s.procs[100].parent=self;
    CHECK(routeGame(s, w, self, game) == mixed);
    s.procs[100].parent=0;
    s.procs[self].parent=102;
    CHECK(routeGame(s, w, self, game) == mixed);
    s.procs[self].parent=0;
    s.procs[100].parent=102; // Stale cyclic ancestry.
    CHECK(routeGame(s, w, self, game) == mixed);
    s.procs[100].parent=0;
    s.procs[101].name=L"launcher.exe"; // An unrelated image splits the family.
    CHECK(routeGame(s, w, self, game) == mixed);
}

void testMixer() {
    using namespace relaymix;
    std::vector<Sample> x(16000), y(16000);
    std::vector<int> acc(16000);
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = i % 2 ? -20000 : 21000;
    Queue a, b;
    a.append(x.data(), 441);
    a.sumInto(acc.data(), 441);
    CHECK(acc[1] == 0);
    a.append(x.data(), 882);
    a.sumInto(acc.data(), 441);
    CHECK(acc[1] == -20000);
    b.append(x.data(), 8000);
    b.sumInto(acc.data(), 441);
    CHECK(finish(acc.data(), y.data(), 441) == 100);
    CHECK(y[0] == 32767 && y[881] == -32768);
    a.clear();
    a.append(nullptr, 2000);
    std::fill(acc.begin(), acc.end(), 0);
    a.sumInto(acc.data(), 441);
    CHECK(finish(acc.data(), y.data(), 441) == 0);
    b.append(x.data(), 3000);
    b.sumInto(acc.data(), 4410);
    CHECK(std::equal(acc.begin(), acc.begin() + 8820, x.begin()));
}

// Check channel order, wraparound, overrun, starvation and reset against a FIFO.
void testQueue() {
    using namespace relaymix;
    constexpr std::size_t limit = rate / 10;
    constexpr std::size_t margin = rate / 50;
    Queue q;
    std::deque<Sample> fifo;
    std::mt19937 rng(12345);
    bool ready = false;
    for (int step = 0; step < 1000; ++step) {
        if (step % 101 == 0) {
            fifo.clear();
            ready = false;
            q.clear();
        }
        const auto frames = rng() % (step % 19 ? 1200 : 6500);
        const bool silent = step % 7 == 0;
        std::vector<Sample> src(frames * channels);
        for (auto& sample : src) {
            sample = static_cast<Sample>(static_cast<int>(rng() % 65536) - 32768);
            fifo.push_back(silent ? 0 : sample);
        }
        q.append(silent ? nullptr : src.data(), frames);
        while (fifo.size() > limit * channels) fifo.pop_front();
        const std::size_t want = 1 + rng() % (step % 31 ? 1300 : 5300);
        std::vector<int> actual(want * channels, -7);
        q.sumInto(actual.data(), want);
        if (fifo.size() / channels >= std::min(limit, want + margin)) ready = true;
        for (auto value : actual) {
            if (fifo.empty()) ready = false;
            if (ready) {
                CHECK(value == -7 + fifo.front());
                fifo.pop_front();
            } else {
                CHECK(value == -7);
            }
        }
    }
}
} // namespace

int main() {
    testRouting();
    testWindowsAndTrees();
    testDescendants();
    testGameNames();
    testGameRouting();
    testGameTrees();
    testMixer();
    testQueue();
    std::cout << "Routing and mixer tests passed.\n";
}
