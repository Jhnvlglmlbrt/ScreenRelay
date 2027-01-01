// Standalone C++17 tests for the dedicated TV browser. No Windows APIs needed.
#include "routing.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>

namespace {
using namespace relay;
constexpr Pid self = 900, tv = 100;
constexpr auto target = Location::target;
constexpr auto other = Location::elsewhere;
constexpr auto hidden = Location::offscreen;
constexpr auto chrome = L"chrome.exe";
const Plan expected{{tv}, {L"TV Chrome"}, {}};

struct Case {
    Snapshot s;
    std::vector<Window> windows{{tv, target}};
    std::set<Name> blocked;
    Case() {
        s.ok = true;
        s.procs = {{10, {0, L"explorer.exe"}}, {self, {10, L"screenrelay.exe"}},
                   {tv, {10, chrome}}, {101, {tv, chrome}}, {102, {101, chrome}}};
    }
    Plan capture(Pid root = tv) const {
        return routeTV(s, windows, self, blocked, root);
    }
};

bool silent(const Plan& p) {
    // A warning in mixed is allowed, but no capture or active app label.
    return p.roots.empty() && p.selected.empty();
}

void check(bool pass, const char* message, int line) {
    if (!pass) {
        std::cerr << "tvtests.cpp:" << line << ": " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

void testIdentity() {
    Case c;
    CHECK(c.capture() == expected); // Start capturing before the first sound.
    c.s.playing = {102};
    CHECK(c.capture() == expected);
    c.s.playing = {tv, 101, 102};
    CHECK(c.capture() == expected); // One root even for multiple audio sessions.
    c.blocked = {L"music.exe", L"game.exe"};
    CHECK(c.capture() == expected);
    c.blocked.insert(lower(L"Chrome.EXE"));
    CHECK(silent(c.capture()));
    c.blocked.clear();
    c.s.ok = false;
    CHECK(silent(c.capture()));
    c.s.ok = true;
    for (auto name : {L"", L"msedge.exe", L"chrome.exe.bak", L"mychrome.exe"}) {
        c.s.procs[tv].name = name;
        CHECK(silent(c.capture()));
    }
    c.s.procs.erase(tv);
    CHECK(silent(c.capture()));
    for (Pid p : {0u, 4u, self}) {
        c.s.procs[p] = {10, chrome};
        c.windows = {{p, target}};
        CHECK(silent(c.capture(p)));
    }
}

void testScreens() {
    Case c;
    c.s.playing = {102};
    c.windows.clear();
    CHECK(silent(c.capture()));
    c.windows = {{101, target}};
    CHECK(silent(c.capture())); // A renderer window cannot grant access to the root.
    for (auto loc : {other, hidden}) {
        c.windows = {{tv, loc}};
        CHECK(silent(c.capture()));
        c.windows.push_back({tv, target});
        CHECK(silent(c.capture()));
        CHECK(c.capture().mixed.count(L"TV Chrome") == 1);
        std::reverse(c.windows.begin(), c.windows.end());
        CHECK(silent(c.capture()));
    }
    c.windows = {{tv, target}, {tv, target}};
    CHECK(c.capture() == expected);
    c.windows.push_back({101, other});
    CHECK(silent(c.capture()));
    c.windows.back().location = target;
    CHECK(c.capture() == expected);
}

void testIsolation() {
    Case c;
    c.s.procs[200] = {10, chrome}; // Independent browser profile.
    c.s.procs[201] = {200, chrome};
    c.s.procs[300] = {10, L"game.exe"};
    c.s.procs[400] = {10, L"discord.exe"};
    c.s.procs[500] = {10, L"music.exe"};
    c.s.playing = {201, 300, 400, 500, self};
    for (auto loc : {other, target, hidden}) {
        c.windows = {{tv, target}, {200, loc}, {300, target}, {400, target},
                     {500, other}, {self, target}};
        CHECK(c.capture() == expected);
    }
    c.windows.erase(c.windows.begin());
    c.windows.front().location = target;
    CHECK(silent(c.capture())); // A personal Chrome window must never replace TV.
    c.windows.push_back({tv, target});
    c.s.procs[300].parent = 102; // External program started by the TV browser.
    CHECK(silent(c.capture()));
    c.s.procs[300].parent = 10;
    CHECK(c.capture() == expected);
    c.s.procs[500].parent = tv;
    CHECK(silent(c.capture()));
    c.s.playing.erase(500);
    c.windows = {{tv, target}};
    c.blocked.insert(L"music.exe");
    CHECK(silent(c.capture())); // Even an inactive blocked child can start playing.
    c.blocked.clear();
    c.s.procs[500].name = L"discordcanary.exe";
    CHECK(silent(c.capture()));
}

void testFeedback() {
    Case c;
    c.s.procs[tv].parent = self;
    CHECK(silent(c.capture()));
    c.s.procs[30] = {self, L"launcher.exe"};
    c.s.procs[tv].parent = 30;
    CHECK(silent(c.capture()));
    c.s.procs[tv].parent = 102; // Inconsistent parent chain, e.g. after PID reuse.
    CHECK(silent(c.capture()));
    c.s.procs[tv].parent = 10;
    c.s.procs[self].parent = 102;
    CHECK(silent(c.capture()));
}
} // namespace

int main() {
    testIdentity();
    testScreens();
    testIsolation();
    testFeedback();
    std::cout << "TV routing tests passed.\n";
}
