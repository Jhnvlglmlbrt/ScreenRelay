#include "tabhost.hpp"
#include "identity.hpp"
#include <shellapi.h>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <string_view>

namespace tabhost {
namespace {
constexpr ULONG_PTR wireTag = 0x53525433; // SRT3
// Keep SRT3's original 4-byte control and 3532-byte PCM packets. Only Mute
// may optionally include a second word, an index into this fixed table.
struct Wire {
    Action action;
    union {
        std::uint32_t code;
        std::int16_t samples[1764];
    };
};
struct Notice {
    std::string_view token;
    const wchar_t* text;
    bool error = false;
};
constexpr Notice notices[] = {
    {"MUTE", L""},
    {"MUTE:MOVED", L"Move more than half of the Chrome window onto the shared display."},
    {"MUTE:INACTIVE", L"Another tab is active. Select the shared tab in its Chrome window."},
    {"MUTE:MINIMIZED", L"Restore the minimized Chrome window."},
    {"MUTE:LOADING", L"The selected tab is loading. Audio will resume when it is ready."},
    {"MUTE:PAUSED", L"ScreenRelay has paused tab audio."},
    {"MUTE:LAYOUT", L"Use one display or two displays in Extend mode."},
    {"MUTE:WINDOW", L"Chrome could not verify the selected window. Restore it and try again."},
    {"MUTE:CHECKING", L"Checking the display and the connection to Chrome."},
    {"MUTE:DETACHED", L"Finish moving the selected tab into a Chrome window."},
    {"MUTE:ERROR", L"Chrome could not capture tab audio. Press Ctrl+Shift+Y on a regular web page to retry.", true},
};
constexpr auto noticeCount = sizeof(notices)/sizeof(notices[0]);
constexpr DWORD controlSize = offsetof(Wire, samples);
constexpr DWORD noticeSize = controlSize + sizeof(Wire::code);
constexpr DWORD pcmSize = sizeof(Request::samples);
constexpr DWORD encodedSize = 4 * (pcmSize / 3);
static_assert(controlSize == 4 && pcmSize == 3528 && encodedSize == 4704);
static_assert(sizeof(Wire) == controlSize + pcmSize && noticeSize == 8);

// Check the absolute executable path and Windows session in both directions.
// The host also retains the GUI process handle so it cannot reconnect to a
// different instance in the middle of a stream.
HANDLE openPeer(DWORD pid) {
    DWORD ourPid = GetCurrentProcessId(), ourSession = 0, peerSession = 0;
    if (pid <= 4 || pid == ourPid || !ProcessIdToSessionId(ourPid, &ourSession) ||
        !ProcessIdToSessionId(pid, &peerSession) || ourSession != peerSession) return nullptr;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!process) return nullptr;
    wchar_t ours[32768], theirs[32768];
    DWORD a = 32768, b = 32768;
    if (QueryFullProcessImageNameW(GetCurrentProcess(), 0, ours, &a) &&
        QueryFullProcessImageNameW(process, 0, theirs, &b) && a && a == b &&
        CompareStringOrdinal(ours, a, theirs, b, TRUE) == CSTR_EQUAL &&
        WaitForSingleObject(process, 0) == WAIT_TIMEOUT) return process;
    CloseHandle(process);
    return nullptr;
}

int sextet(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// Chrome serializes these messages as plain quoted ASCII. This fixed-size
// PCM block is a multiple of three bytes, so padding is never valid.
bool decode(std::string_view json, Wire& out) {
    if (json.size() < 2 || json.front() != '"' || json.back() != '"') return false;
    json.remove_prefix(1);
    json.remove_suffix(1);
    if (json == "HELLO") out.action = Action::Hello;
    else if (json == "POLL") out.action = Action::Poll;
    else if (json.size() != encodedSize) {
        for (std::uint32_t code=0; code<noticeCount; ++code) {
            if (json != notices[code].token) continue;
            out.action = Action::Mute;
            out.code = code;
            return true;
        }
        return false;
    }
    else {
        out.samples[0] = 0; // Start the array member's lifetime before byte writes.
        auto dest = reinterpret_cast<unsigned char*>(out.samples);
        for (std::size_t i = 0; i < encodedSize; i += 4) {
            int a = sextet(json[i]), b = sextet(json[i+1]);
            int c = sextet(json[i+2]), d = sextet(json[i+3]);
            if (a < 0 || b < 0 || c < 0 || d < 0) return false;
            *dest++ = static_cast<unsigned char>((a << 2) | (b >> 4));
            *dest++ = static_cast<unsigned char>((b << 4) | (c >> 2));
            *dest++ = static_cast<unsigned char>((c << 6) | d);
        }
        out.action = Action::Pcm;
    }
    return true;
}

// Binary Win32 I/O avoids text-mode CR/LF conversion in GUI executables.
bool readExact(HANDLE pipe, void* dest, DWORD length) {
    auto p = static_cast<unsigned char*>(dest);
    while (length) {
        DWORD got = 0;
        if (!ReadFile(pipe, p, length, &got, nullptr) || !got) return false;
        p += got;
        length -= got;
    }
    return true;
}

bool respond(HANDLE pipe, Reply reply, bool probe = false) {
    std::string_view json;
    switch (reply) {
        case Reply::Primary: json = probe ? "\"+PRIMARY\"" : "\"PRIMARY\""; break;
        case Reply::Secondary: json = probe ? "\"+SECONDARY\"" : "\"SECONDARY\""; break;
        case Reply::Paused: json = probe ? "\"+PAUSED\"" : "\"PAUSED\""; break;
        default: json = "\"STOP\""; break;
    }
    const auto length = static_cast<std::uint32_t>(json.size());
    char msg[16];
    std::memcpy(msg, &length, 4);
    std::memcpy(msg + 4, json.data(), length);
    DWORD sent = 0;
    while (sent < length + 4) {
        DWORD count = 0;
        if (!WriteFile(pipe, msg + sent, length + 4 - sent, &count, nullptr) || !count)
            return false;
        sent += count;
    }
    return true;
}

struct Bridge {
    HWND gui = nullptr;
    DWORD pid = 0;
    HANDLE process = nullptr;

    Reply forward(Wire& req) {
        if (!process) {
            if (req.action != Action::Hello) return Reply::Stop;
            gui = FindWindowW(L"ScreenRelay.Main.1", nullptr);
            if (!gui || !GetWindowThreadProcessId(gui, &pid)) return Reply::Stop;
            process = openPeer(pid);
            if (!process) return Reply::Stop;
        }
        DWORD owner = 0;
        if (WaitForSingleObject(process, 0) != WAIT_TIMEOUT ||
            !GetWindowThreadProcessId(gui, &owner) || owner != pid) return Reply::Stop;
        const DWORD size = req.action == Action::Pcm ? sizeof(Wire) :
            req.action == Action::Mute && req.code ? noticeSize : controlSize;
        COPYDATASTRUCT packet{wireTag, size, &req};
        DWORD_PTR reply = 0;
        constexpr UINT flags = SMTO_BLOCK | SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT;
        if (!SendMessageTimeoutW(gui, WM_COPYDATA, GetCurrentProcessId(),
                reinterpret_cast<LPARAM>(&packet), flags,
                req.action == Action::Pcm ? 350 : 1500, &reply) ||
            reply > static_cast<DWORD_PTR>(Reply::Paused)) return Reply::Stop;
        return static_cast<Reply>(reply);
    }

    ~Bridge() {
        if (!process) return;
        Wire end{Action::End, {}};
        forward(end);
        CloseHandle(process);
    }
};
} // namespace

bool parse(WPARAM sender, LPARAM data, Request& result) {
    if (!data || !sender || sender != static_cast<DWORD>(sender)) return false;
    const auto* packet = reinterpret_cast<const COPYDATASTRUCT*>(data);
    if (packet->dwData != wireTag || !packet->lpData ||
        (packet->cbData != controlSize && packet->cbData != noticeSize &&
         packet->cbData != sizeof(Wire))) return false;
    std::uint32_t kind;
    std::memcpy(&kind, packet->lpData, sizeof(kind));
    if (kind > static_cast<std::uint32_t>(Action::End)) return false;
    const auto action = static_cast<Action>(kind);
    if ((action == Action::Pcm) != (packet->cbData == sizeof(Wire))) return false;
    std::uint32_t code = 0;
    if (packet->cbData == noticeSize) {
        if (action != Action::Mute) return false;
        std::memcpy(&code, static_cast<const char*>(packet->lpData) + controlSize, sizeof(code));
        if (!code || code >= noticeCount) return false;
    }
    HANDLE peer = openPeer(static_cast<DWORD>(sender));
    if (!peer) return false;
    CloseHandle(peer);
    result.action = action;
    result.reason = notices[code].text;
    result.captureError = notices[code].error;
    if (action == Action::Pcm)
        std::memcpy(result.samples, static_cast<const char*>(packet->lpData) + controlSize, pcmSize);
    return true;
}

int runIfHost() {
    int count = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv) return 1;
    const bool authorized = count > 1 && std::wcscmp(argv[1], tabOrigin) == 0;
    LocalFree(argv);
    if (count == 1) return -1;
    if (!authorized) return 1;

    HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetFileType(in) != FILE_TYPE_PIPE || GetFileType(out) != FILE_TYPE_PIPE) return 2;
    Bridge bridge;
    char json[encodedSize + 2];
    Wire req{};
    for (;;) {
        std::uint32_t length = 0;
        if (!readExact(in, &length, sizeof(length))) return 0;
        if (!length || length > sizeof(json) || !readExact(in, json, length) ||
            !decode(std::string_view(json, length), req)) {
            respond(out, Reply::Stop);
            return 3;
        }
        // A second HELLO probes for diagnostic support. It is a poll to the
        // GUI, so an older connection cannot reacquire a superseded session.
        const bool probe = bridge.process && req.action == Action::Hello;
        if (probe) req.action = Action::Poll;
        const auto reply = bridge.forward(req);
        if (!respond(out, reply, probe)) return 4;
        if (reply == Reply::Stop) return 0;
    }
}
} // namespace tabhost
