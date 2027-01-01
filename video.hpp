#pragma once
#include <windows.h>

// Single-threaded. Call tick on the same thread that owns the output HWND.
class Video {
public:
    Video();
    ~Video();
    Video(const Video&) = delete;
    Video& operator=(const Video&) = delete;
    bool start(HWND output, HMONITOR display);
    void tick();
    void stop();
    const wchar_t* status() const;
    bool failed() const;
private:
    struct State;
    State* state = nullptr;
};
