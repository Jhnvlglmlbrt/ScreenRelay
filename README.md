# ScreenRelay

Share your second display in Discord with audio from **one Chrome tab** or **one game**. Switch between them while the same LIVE window stays open. Keep listening through your headphones.

**Windows 11 x64** · **Portable EXE** · **No virtual audio driver** · **No administrator access**

**[Download ScreenRelay.exe](https://github.com/Jhnvlglmlbrt/ScreenRelay/releases/latest/download/ScreenRelay.exe)** · [Release notes and checksum](https://github.com/Jhnvlglmlbrt/ScreenRelay/releases/latest)

[Setup](#first-time-setup) · [Start a stream](#start-a-stream) · [Movie and Game](#movie-and-game) · [Video settings](#video-settings) · [Troubleshooting](#troubleshooting) · [Build from source](#build-from-source)

> In Discord, share the **ScreenRelay LIVE** application with sound enabled. Sharing a monitor directly bypasses ScreenRelay’s audio filter.

## What gets shared?

| Source | You hear it | Viewers hear it in One Chrome tab mode |
| --- | --- | --- |
| The selected tab, active in its window on the TV | Yes | Yes |
| The same tab after moving its window back to the main display | Yes | No |
| Other Chrome tabs, Spotify, games or Discord call audio | Yes, if playing | No |
| Your microphone | Depends on your mic settings | Controlled separately by Discord |

By default, viewers see the **whole selected display**, including other windows and notifications. Use **Video…** before starting LIVE to share a smaller area. Covering the movie with another window does not mute the selected tab.

## First-time setup

### 1. Choose the display and audio output

Use the Discord desktop app, Chrome 116 or later and **two active displays**. Press **Win + P** and choose **Extend**. Keep your headphones selected as the Windows default.

Save [ScreenRelay.exe](https://github.com/Jhnvlglmlbrt/ScreenRelay/releases/latest/download/ScreenRelay.exe) in a permanent folder and open it. This portable build is unsigned. Set the following options in **Settings**.

| Setting | Choose |
| --- | --- |
| **Display to share** | The TV or second monitor your friends should see |
| **Spare audio output** | An unused, active HDMI or DisplayPort playback device |
| **Audio source** | **One Chrome tab** for your existing browser profile |

![ScreenRelay settings with the TV selected, a spare monitor audio output and One Chrome tab](docs/images/settings.png)

*Windows screenshot from the documentation build. Your display and audio device names will differ.*

ScreenRelay plays a second copy of the selected sound so Discord can capture it as application audio. The spare device can belong to a different display. It can even be a monitor without speakers if Windows lists an active audio endpoint. If it has speakers, turn them down on the device itself. **Keep ScreenRelay unmuted in Windows.** Selecting your headphones for both copies can cause echo.

### 2. Connect Chrome once

1. Click **Connect Chrome** or **Extension…**. Choose **Connect** in the dialog, then **Copy path** on the next screen.
2. In your usual Chrome profile, open `chrome://extensions` and enable **Developer mode**.
3. Click **Load unpacked**, paste the copied folder path and click **Select Folder**. The folder picker can look empty because it shows folders only. The folder is `%LOCALAPPDATA%\ScreenRelay\ChromeTab`.
4. Pin **ScreenRelay — Tab Audio** in Chrome to see its status. Check **Ctrl + Shift + Y** at `chrome://extensions/shortcuts` if another extension uses it.

![Chrome connection dialog showing the local folder and Connect button](docs/images/extension.png)

*ScreenRelay shows the local installation path before you connect. The screenshot uses a placeholder for your Windows profile.*

**Upgrading from the [original release](https://github.com/Jhnvlglmlbrt/ScreenRelay/releases/tag/portable)?** Close the old ScreenRelay app, open the new EXE and use **Extension… → Connect**. In `chrome://extensions`, click **Reload** on the existing extension card. Your movie can stay open. Reloading the extension enables detailed reasons when tab audio pauses.

## Start a stream

1. Click **Open LIVE**. Leave the LIVE window on your main display. It mirrors the TV.
2. In the movie tab, press **Ctrl + Shift + Y** once. If it is on your main display, move its window to the TV. No new browser window or page reload is needed.
3. Look for **LIVE** on the extension and movement on the **Stream audio** meter while the movie plays.
4. In Discord, choose **Share Your Screen → Applications → ScreenRelay LIVE**, enable sound and start sharing.
5. Once your friend sees the picture, click **−** on LIVE to move it to the tray. If the picture freezes, restore LIVE and leave it behind your other windows.

You can change videos in the same tab. Keep the tab active in its own window, with **more than half of the window** on the shared display. Using another app on the main monitor is fine. Switching tabs in the movie window, minimizing Chrome or moving it away pauses stream audio. Moving it back and activating the selected tab resumes transmission. There can be a short delay.

**Quick start** remembers the secondary display, spare output and video settings when you start in Movie mode. Leave **Open LIVE automatically next time** checked to skip setup. Hold **Shift** when launching to open Settings instead. You still choose the tab and start sharing in Discord yourself.

| Shortcut | Action |
| --- | --- |
| **Ctrl + Shift + Y** in Chrome | Select this tab, switch to another tab or release the selected tab |
| **Ctrl + Shift + F7** | Switch to Movie and use the selected Chrome tab |
| **Ctrl + Shift + F8** | Switch to Game and use the saved game EXE |
| **Ctrl + Shift + F9** | Mute or unmute stream audio |
| **Ctrl + Shift + F10** | Move LIVE to the tray or restore it |

Click the tray icon to restore LIVE. Right-click for presets, **Why no audio?**, **Scan now**, **Settings**, audio controls, **Move off-screen**, **Stop sharing** and **Exit ScreenRelay**. If another app owns a shortcut, use these controls instead. End your Discord stream when you finish.

## Movie and Game

Both presets keep the same display, video area, spare output and LIVE window. Leave Discord sharing that window. Switching audio sources can cause a brief silence. The mute button stays in effect across both presets.

- **Movie** selects **One Chrome tab**. Press **Ctrl + Shift + Y** on your tab once. While you are in Game mode the extension pauses transmission. If the tab is still connected, Movie reuses it. If Chrome closed the connection, select the tab again.
- **Game** selects **Game only**. Move the game to the shared display. Click **Choose game…** and select its executable from the windows there. Before starting LIVE, you can also type a single EXE name. The app remembers that name for the next switch. If you have not selected a game yet, Game stays silent until you choose one.

![Game preset showing the executable field and Choose game button](docs/images/game.png)

ScreenRelay uses the EXE filename and the window location to find the game. It mutes a missing or minimized game, conflicting instances and process trees with unrelated helpers. If the game launches a separate overlay or helper, Game may stay silent. A different program with the same filename can match the saved name. Verify the selected EXE before sharing.

## Video settings

Open **Video…** before starting LIVE. For a running stream, stop LIVE before changing the video area.

![Video settings with frame rate, size limit, mouse pointer, taskbar and rectangle controls](docs/images/video.png)

- **Frame rate target** offers 15, 30 and 60 FPS. **Initial LIVE size limit** offers 720p, 1080p and 1440p. The source and available desktop space limit the initial size. Discord controls the transmitted quality.
- Clear **Show mouse pointer** to omit the system pointer. This can increase CPU use. A cursor drawn by a game remains part of its image.
- **Exclude taskbar area** uses the Windows work area. Auto-hidden taskbars, overlays and notifications may still appear.
- Enable **Share only a rectangle** to enter a region in physical pixels from the top left of the selected display. For the center of a 1920 × 1080 display, try left 320, top 180, width 1280 and height 720. Check LIVE before sharing. Only the picture is cropped. Audio still follows the selected display.

## If the TV disconnects

With two extended displays, a secondary TV and a separate audio output, ScreenRelay tries to keep LIVE open with a black picture and silent audio. It waits for the original Windows display path and audio device ID, checks the layout twice and tests the output before resuming. Use **Scan now** in Settings or the tray to check again.

If Windows assigns a different device ID, changes the TV to the primary display or makes the spare output the default, restore the original setup or stop LIVE and select the devices yourself. A cropped picture requires the original resolution to resume automatically. If Windows moved your movie window to the main display, move it back to the TV. If Discord ended screen sharing, select LIVE again.

## Check audio isolation

Mute your Discord microphone for a quick test with a friend. Play a game on the main display with the movie paused. Your friend should hear silence. Resume the movie, then move its window off the TV. Your friend should hear the film and then silence again. The meter shows ScreenRelay’s signal. Only a listener can confirm the final Discord stream.

## Troubleshooting

Click **Why no audio?** in Settings or the tray for the current reason. ScreenRelay checks the selected source and recent audio activity. Only your listeners can verify the sound received through Discord.

| Symptom | What to check |
| --- | --- |
| **WAIT** or a flat meter | Start LIVE, activate the selected tab and move its window fully onto the shared display. Click **Unmute stream audio** if shown. |
| **ERR** or no shortcut response | Reconnect the extension, reload its card in Chrome and check the shortcut. Use a regular video page. |
| Meter moves but viewers hear nothing | Enable sound for the LIVE application stream. Check the spare output and Windows volume mixer. |
| Friends hear other apps | Stop sharing. Check the Discord source, the **One Chrome tab** mode and your microphone. |
| Picture freezes in the tray | Restore LIVE. Try **Move off-screen** in the tray menu, or keep LIVE open behind another app on the main display. |
| Black video | Some protected media blocks capture. Try a regular, unprotected video to test the setup. |
| Display or audio hardware changed | Try **Scan now**. If the original devices cannot be matched, stop capture, click **Refresh** and reselect them. |

## Other audio modes

- **Apps on this display** captures eligible app processes using WASAPI. Enter comma-separated EXE names in **Always mute** to exclude them. Discord is excluded automatically. Apps with ambiguous windows across displays may be muted.
- **TV Chrome only** opens a separate Chrome profile when you click **TV Chrome**. All tabs in that profile may contribute audio. Use **One Chrome tab** for a single existing tab.

## Local data and removal

ScreenRelay mirrors the display locally. Discord sends the stream to your call. ScreenRelay does not record audio or video to disk. In tab mode, the extension uses Chrome tab capture and a local native messaging connection. Losing that connection silences the tab stream. There is no system audio fallback.

Connecting Chrome extracts the extension and a native host manifest under `%LOCALAPPDATA%\ScreenRelay`. Windows stores the host registration under `HKCU\Software\Google\Chrome\NativeMessagingHosts\com.screenrelay.tab` and quick-start settings and the game filename under `HKCU\Software\ScreenRelay`. Moving the EXE may require connecting again.

To uninstall, stop capture, choose **Extension… → Disconnect**, remove the extension from Chrome, exit ScreenRelay and delete the EXE. You can then remove the extracted files. If you used **TV Chrome**, back up anything you want to keep from its separate `ChromeTV` profile first.

## Build from source

The desktop app uses C++17 and Win32. The Chrome extension uses JavaScript and Manifest V3. Its nine files are embedded at build time.

- **Windows** — Install Zig 0.13.0 on PATH and run `build.cmd`.
- **Linux** — Run `./build.sh` with Zig 0.13.0. Set `ZIG` and `OUT` to override the compiler path and output folder.
- **Output** — `build/ScreenRelay.exe`.
- **Tests** — Run `./check.sh` on Linux with g++ and Node.js 20+. The suite uses Windows and Chrome API mocks. Check a real Discord call separately.
- **Windows video test** — The [preview workflow](.github/workflows/preview.yml) builds a small Win32 test with MSVC. It checks a cropped color sample, black frames in standby and a new color after resuming on the same window. It does not record the desktop.
- **Documentation** — On a clean Windows profile, run `build.cmd docs`, then `./tools/capture.ps1 -Exe ./build/docs/ScreenRelay.exe -OutputDir ./docs/images` in PowerShell. This separate build uses sample hardware, allows window screenshots and checks the preset buttons and dialogs. Distribute only the regular build.
