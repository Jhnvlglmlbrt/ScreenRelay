#pragma once
#include <windows.h>

// Single-threaded. Call tick on the same thread that owns the output HWND.
class Video {
public:
    Video();
    ~Video();
    Video(const Video&) = delete;
    Video& operator=(const Video&) = delete;
    // Crop is relative to the monitor's top left. An all-zero RECT means
    // full screen. Invalid or empty results leave LIVE black and set failed().
    void configure(bool cursor, bool hideTaskbar, RECT crop);
    // Reuse the same output HWND after standby. Pass the explicitly matched
    // source only. A secondary display cannot turn into a primary on resume.
    bool start(HWND output, HMONITOR display);
    // Drop all capture resources, keep the presenter and show a black frame.
    // Continue ticking to redraw if the window is moved or resized.
    bool standby(HWND output);
    void tick();
    // Final teardown when the output HWND is being destroyed.
    void stop();
    const wchar_t* status() const;
    bool failed() const;
private:
    struct State;
    void window(HWND output);
    State* state = nullptr;
    bool includeCursor = true, workOnly = false;
    RECT region{};
};
