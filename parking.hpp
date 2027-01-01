#pragma once
#include <climits>
#include <cstdint>
#include <vector>

namespace parking {
// Physical screen coordinates, with exclusive right and bottom edges like RECT.
struct Box { int left, top, right, bottom; };

// Keep only a 2 x 2 corner of the outer resize frame on the home display.
// The caller supplies full monitor rectangles and moves the unchanged window.
inline bool choose(Box home, const std::vector<Box>& others, int w, int h, Box& result) {
    using Wide = std::int64_t;
    constexpr Wide edge = 2;
    if (w <= edge || h <= edge || Wide(home.right) - home.left < edge ||
        Wide(home.bottom) - home.top < edge) return false;
    for (const auto& m : others)
        if (m.left >= m.right || m.top >= m.bottom) return false;

    // Lower right, lower left, upper right, upper left. A diagonal monitor
    // might cover a corner even if it shares no edge with the home display.
    const Wide xs[] = {home.right - edge, home.left + edge - w};
    const Wide ys[] = {home.bottom - edge, home.top + edge - h};
    for (Wide y : ys) {
        for (Wide x : xs) {
            if (x < INT_MIN || y < INT_MIN || x + w > INT_MAX || y + h > INT_MAX)
                continue;
            bool free = true;
            for (const auto& m : others) {
                if (x < m.right && x + w > m.left && y < m.bottom && y + h > m.top) {
                    free = false;
                    break;
                }
            }
            if (free) {
                result = {int(x), int(y), int(x + w), int(y + h)};
                return true;
            }
        }
    }
    return false;
}
} // namespace parking
