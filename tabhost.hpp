#pragma once
#include <windows.h>
#include <cstdint>

namespace tabhost {
enum class Reply : int { Stop = 0, Primary = 1, Secondary = 2, Paused = 3 };
enum class Action { Hello, Poll, Mute, Pcm, End };
struct Request {
    Action action;
    std::int16_t samples[1764]; // 882 stereo frames at 44.1 kHz.
    // Local constants populated by parse(). No pointers cross processes.
    const wchar_t* reason = L"";
    bool captureError = false;
};

// Called before the singleton check. Only a normal GUI launch returns -1.
int runIfHost();
// Call only during WM_COPYDATA. The UI owns session selection by sender PID.
bool parse(WPARAM sender, LPARAM data, Request& result);
}
