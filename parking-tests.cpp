#include "parking.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>

namespace {
using parking::Box;
using Wide = std::int64_t;
constexpr Box mainScreen{0, 0, 1920, 1080};
constexpr Box leftScreen{-1920, 0, 0, 1080};
constexpr Box rightScreen{1920, 0, 3840, 1080};
constexpr Box below{0, 1080, 1920, 2160};
constexpr Box above{0, -1080, 1920, 0};

void check(bool pass, const char* message, int line) {
    if (pass) return;
    std::cerr << "parking-tests.cpp:" << line << ": " << message << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

Wide span(int a, int b, int c, int d) {
    return Wide(std::min(b, d)) - std::max(a, c);
}

void expect(Box home, const std::vector<Box>& others, int x, int y,
            int w = 800, int h = 600) {
    Box b{};
    CHECK(parking::choose(home, others, w, h, b));
    CHECK(b.left == x && b.top == y);
    CHECK(Wide(b.right) - b.left == w && Wide(b.bottom) - b.top == h);
    CHECK(span(b.left, b.right, home.left, home.right) == 2);
    CHECK(span(b.top, b.bottom, home.top, home.bottom) == 2);
    for (auto m : others)
        CHECK(span(b.left, b.right, m.left, m.right) <= 0 ||
              span(b.top, b.bottom, m.top, m.bottom) <= 0);
}

void refuse(Box home, const std::vector<Box>& others, int w = 800, int h = 600) {
    Box result{1, 2, 3, 4};
    CHECK(!parking::choose(home, others, w, h, result));
    CHECK(result.left == 1 && result.top == 2 && result.right == 3 && result.bottom == 4);
}
}

int main() {
    expect(mainScreen, {}, 1918, 1078);
    expect(mainScreen, {leftScreen}, 1918, 1078);
    expect(mainScreen, {rightScreen}, -798, 1078);
    expect(mainScreen, {above}, 1918, 1078);
    expect(mainScreen, {below}, 1918, -598);
    expect(mainScreen, {below, rightScreen}, -798, -598);
    expect(leftScreen, {mainScreen, rightScreen}, -2718, 1078);
    expect({-3840, -2160, -1920, -1080}, {leftScreen, mainScreen}, -1922, -1082);
    expect({-3840, -2160, -1920, -1080}, {{-1920, -1080, 0, 0}, mainScreen}, -4638, -1082);
    // A monitor even a single pixel inside the window blocks that candidate.
    expect(mainScreen, {{2717, 1677, 3100, 2100}}, -798, 1078);
    expect(mainScreen, {{2718, 1677, 3100, 2100}}, 1918, 1078);
    expect(mainScreen, {{1920, 0, 3840, 1078}}, 1918, 1078);
    expect(mainScreen, {{1920, 1080, 3000, 2000}}, -798, 1078);
    expect(mainScreen, {rightScreen, {0, 1080, 1920, 1600}}, -4098, -2198, 4100, 2200);
    refuse(mainScreen, {leftScreen, rightScreen});
    refuse(mainScreen, {above, below});
    refuse(mainScreen, {mainScreen});
    refuse(mainScreen, {{20, 10, 0, 50}});
    refuse({0, 0, 1, 50}, {});
    refuse({0, 100, 50, 0}, {});
    refuse(mainScreen, {}, 0, 600);
    refuse(mainScreen, {}, 800, -1);
    refuse(mainScreen, {}, 2, 600);
    refuse(mainScreen, {}, 800, 2);
    expect({0, 0, INT_MAX, INT_MAX}, {}, -798, -598);
    expect({INT_MIN, INT_MIN, 0, 0}, {}, -2, -2, INT_MAX, INT_MAX);
    expect({INT_MIN, INT_MIN, INT_MIN + 2, INT_MIN + 2}, {}, INT_MIN, INT_MIN);
    refuse({INT_MIN, INT_MIN, INT_MAX, INT_MAX}, {});
    refuse({INT_MAX, 0, INT_MIN, 128}, {});
    std::cout << "Parking tests passed.\n";
}
