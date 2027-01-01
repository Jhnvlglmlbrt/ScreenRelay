#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// UI thread owns this object. Feed it fresh, disjoint process roots at least
// twice a second. Lost updates expire automatically rather than sharing stale audio.
class Audio {
public:
    Audio();
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;
    void start(const std::wstring& endpoint);
    void update(const std::vector<DWORD>& pids);
    // Either call pins the session to tab-only audio until the next start().
    // The PCM is copied synchronously. Supply 44.1 kHz interleaved stereo.
    void tab(const std::int16_t* stereo, std::size_t frames);
    void muteTab();
    void stop();
    int peak() const;
    int live() const;
    std::wstring error() const;
    bool failed() const;
    bool outputReady() const;
private:
    struct State;
    State* s;
};
