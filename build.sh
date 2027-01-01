#!/bin/sh
set -eu
cd "$(dirname "$0")"
ZIG="${ZIG:-zig}"
OUT="${OUT:-build}"
mkdir -p "$OUT"
"$ZIG" rc /fo "$OUT/ScreenRelay.res" app.rc
"$ZIG" c++ -target x86_64-windows-gnu -std=c++17 -DUNICODE -D_UNICODE -DNOMINMAX \
  -U_WIN32_WINNT -D_WIN32_WINNT=0x0A00 -O2 -Wall -Wextra -Wpedantic -s -Wl,--subsystem,windows \
  main.cpp tray.cpp tracker.cpp audio.cpp video.cpp tvbrowser.cpp tabhost.cpp chromesetup.cpp "$OUT/ScreenRelay.res" -o "$OUT/ScreenRelay.exe" \
  -lmmdevapi -lole32 -luuid -ld3d11 -ldxgi -ld2d1 -lgdi32 -luser32 -ldwmapi -lcomctl32 -loleaut32 -lshell32 -ladvapi32
