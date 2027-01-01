#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace relaymix {
constexpr unsigned rate = 44100;
constexpr unsigned channels = 2;
using Sample = std::int16_t;

// One bounded, interleaved stereo queue per app. Clock drift or a suspended
// renderer must never build up a long backlog. Output starts with a short
// cushion because capture and render notifications have independent timing.
class Queue {
    static constexpr std::size_t capacity = rate/10 * channels;
    static constexpr std::size_t warmup = rate/50 * channels;
    std::array<Sample, capacity> slots{};
    std::size_t head = 0, count = 0;
    bool primed = false;
public:
    void clear() { head = count = 0; primed = false; }
    void append(const Sample* p, std::size_t frames) {
        auto n = frames * channels;
        if (n > capacity) {
            if (p) p += n - capacity;
            n = capacity;
        }
        // Drop the oldest complete stereo frames, preserving channel order.
        if (count + n > capacity) {
            head = (head + count + n - capacity) % capacity;
            count = capacity - n;
        }
        auto tail = (head + count) % capacity;
        for (std::size_t i = 0; i < n; ++i) {
            slots[tail] = p ? p[i] : 0;
            if (++tail == capacity) tail = 0;
        }
        count += n;
    }
    void sumInto(int* mix, std::size_t frames) {
        const auto n = frames * channels;
        if (!primed && count < std::min(capacity, n + warmup)) return;
        primed = true;
        auto used = std::min(n, count);
        for (std::size_t i = 0; i < used; ++i) {
            mix[i] += slots[head];
            if (++head == capacity) head = 0;
        }
        count -= used;
        if (used < n) primed = false;
    }
};

inline int finish(const int* sum, Sample* dest, std::size_t frames) {
    int peak = 0;
    for (std::size_t i = 0; i < frames * channels; ++i) {
        int v = std::clamp(sum[i], -32768, 32767);
        dest[i] = static_cast<Sample>(v);
        peak = std::max(peak, v < 0 ? -v : v);
    }
    return (peak * 100 + 32767) / 32768;
}
}
