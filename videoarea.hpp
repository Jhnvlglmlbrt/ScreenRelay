#pragma once
#include <cstdint>
#include <limits>

// Physical pixels, with exclusive right and bottom edges as in a Win32 RECT.
// Kept separate from Windows headers so all validation runs in native tests.
namespace videoarea {
struct Rect {
    std::int32_t left{}, top{}, right{}, bottom{};
    bool operator==(const Rect& b) const {
        return left == b.left && top == b.top && right == b.right && bottom == b.bottom;
    }
    bool valid() const {
        return left < right && top < bottom;
    }
};

inline bool contains(const Rect& outer, const Rect& inner) {
    return inner.valid() && inner.left >= outer.left && inner.top >= outer.top &&
           inner.right <= outer.right && inner.bottom <= outer.bottom;
}

// Screen and work are virtual desktop coordinates. Crop is relative to the
// physical monitor origin, even when the work area starts farther inside.
// Return a virtual-desktop rectangle, or an empty result to fail closed.
inline Rect select(Rect screen, Rect work, bool hideTaskbar, Rect crop) {
    const std::int64_t w = std::int64_t(screen.right) - screen.left;
    const std::int64_t h = std::int64_t(screen.bottom) - screen.top;
    constexpr auto maxSize = (std::numeric_limits<std::int32_t>::max)();
    if (!screen.valid() || w > maxSize || h > maxSize) return {};

    Rect result = screen;
    if (!(crop == Rect{})) {
        // Never reinterpret an invalid custom selection as a full screen.
        if (!crop.valid() || crop.left < 0 || crop.top < 0 ||
            crop.right > w || crop.bottom > h) return {};
        result = {screen.left + crop.left, screen.top + crop.top,
                  screen.left + crop.right, screen.top + crop.bottom};
    }
    if (hideTaskbar) {
        if (!contains(screen,work)) return {};
        if (result.left < work.left) result.left = work.left;
        if (result.top < work.top) result.top = work.top;
        if (result.right > work.right) result.right = work.right;
        if (result.bottom > work.bottom) result.bottom = work.bottom;
    }
    return result.valid() ? result : Rect{};
}
} // namespace videoarea
