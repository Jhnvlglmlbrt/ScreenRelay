@echo off
setlocal
cd /d "%~dp0"
set "OUT=build"
set "FLAGS="
if /I "%~1"=="docs" (
  set "OUT=build\docs"
  set "FLAGS=-DSCREENRELAY_DOCS"
)
if not exist "%OUT%" mkdir "%OUT%"
zig rc /fo %OUT%\ScreenRelay.res app.rc
if errorlevel 1 exit /b 1
zig c++ %FLAGS% -target x86_64-windows-gnu -std=c++17 -DUNICODE -D_UNICODE -DNOMINMAX -U_WIN32_WINNT -D_WIN32_WINNT=0x0A00 -O2 -Wall -Wextra -Wpedantic -s -Wl,--subsystem,windows main.cpp tray.cpp tracker.cpp audio.cpp video.cpp tvbrowser.cpp tabhost.cpp chromesetup.cpp %OUT%\ScreenRelay.res -o %OUT%\ScreenRelay.exe -lmmdevapi -lole32 -luuid -ld3d11 -ldxgi -ld2d1 -lgdi32 -luser32 -ldwmapi -lcomctl32 -loleaut32 -lshell32 -ladvapi32
if errorlevel 1 exit /b 1
echo Built %OUT%\ScreenRelay.exe
