<div align="center">

# LiveWallpaper

**A tiny native live video wallpaper app for Windows**

260 KB single exe · zero third-party dependencies · hardware decoding · C++17

[![Release](https://img.shields.io/github/v/release/zhouyingchengyyds/LiveWallpaper?style=flat-square&color=2ea44f)](https://github.com/zhouyingchengyyds/LiveWallpaper/releases/latest)
[![License](https://img.shields.io/github/license/zhouyingchengyyds/LiveWallpaper?style=flat-square)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20x64-0078D6?style=flat-square)](https://github.com/zhouyingchengyyds/LiveWallpaper/releases/latest)
[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square)](https://github.com/zhouyingchengyyds/LiveWallpaper)
[![Dependencies](https://img.shields.io/badge/dependencies-none-brightgreen?style=flat-square)](https://github.com/zhouyingchengyyds/LiveWallpaper)

[Download](#download) · [Features](#features) · [How it works](#how-it-works) · [Build from source](#build-from-source) · [简体中文](README.zh-CN.md)

</div>

---

## Overview

LiveWallpaper lets you pick a local video and play it behind your desktop icons as a live wallpaper on Windows — without slowing your machine down.

Instead of Electron / WPF / WebView2, it is built from scratch with **C++17 + Win32 + Direct3D 11 + Media Foundation**:

- **A single 260 KB exe** is the whole app — static CRT, no runtime, no installer, no third-party libraries;
- **Decoding and rendering stay on the GPU**, and playback pauses automatically while fullscreen games or videos are running;
- **Windows picks the GPU**: the app follows the integrated / dedicated GPU preference you set in Windows Graphics settings.

## Features

- **Video as wallpaper** — MP4 / MKV / AVI / WMV / MOV / WebM / M4V / MPG / TS / FLV and more (whatever your installed Media Foundation codecs support), cover-cropped to fill the screen and placed beneath your desktop icons.
- **Hardware decoding** — Media Foundation Source Reader + D3D11 Video Processor: NV12 frames are converted to BGRA on the GPU and go straight into the render pipeline; falls back to software decoding automatically.
- **GPU chosen by Windows** — no adapter enumeration, no hard-coded GPU; respects the integrated / dedicated preference in Settings → System → Display → Graphics.
- **Multi-monitor** — one independent wallpaper window per monitor, each cover-cropped to its own aspect ratio.
- **WYSIWYG preview** — the in-app preview runs the same render pipeline (no screen capture or reading). It only takes the monitor's aspect ratio, so what you see in the preview is exactly what you get on the desktop.
- **Auto-pause on fullscreen** — pauses decoding and rendering when a fullscreen game / video / presentation is detected, then resumes afterwards without fast-forwarding.
- **Frame-accurate pacing** — aligns to video frame timestamps with a high-resolution waitable timer; draws and presents only when a new frame arrives.
- **Silent** — video stream only, no audio device.
- **Lives in the tray** — closing the main window hides it to the notification area; the tray menu brings it back or exits.
- **Autostart** — one toggle; `--autostart` starts silently and restores the last wallpaper.
- **Native dark UI** — custom-drawn with Direct2D + DirectWrite, Per-Monitor V2 DPI aware, with a dark title bar.
- **English and Chinese UI** — follows the Windows display language automatically, and the button in the top-right corner switches languages instantly; your choice is remembered.
- **Self-healing** — re-attaches the wallpaper and rebuilds swap chains after an Explorer restart or a resolution / display layout change.

## Download

Grab `LiveWallpaper.exe` from [Releases](https://github.com/zhouyingchengyyds/LiveWallpaper/releases/latest) and double-click it — no installation required.

The UI language follows your Windows display language (English or Simplified Chinese); use the button in the top-right corner to switch at any time.

1. Click **Choose Video** and pick a local video; the preview mirrors the selected monitor's aspect ratio in real time.
2. With multiple monitors, switch the target monitor below the preview.
3. Click **Apply Wallpaper** — the video now plays behind your desktop icons.
4. Turn on **Start with Windows** if you want it to launch automatically.
5. Click **Stop Wallpaper** to return to a static desktop.

Settings are stored in `HKCU\Software\LiveWallpaper\Settings` and the autostart entry in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`; nothing else is left behind. Diagnostic logs are written to `%TEMP%\LiveWallpaper.log`.

**Requirements**: Windows 10 / 11 x64.

## How it works

| Area | Approach |
|---|---|
| Language / build | C++17, Win32, MSVC static runtime (`/MT`), one-shot build with `build.bat` |
| Decoding | `IMFSourceReader` + `IMFDXGIDeviceManager` hardware decoding, `ID3D11VideoProcessor` outputs BGRA; fallback is software decoding with RGB32 upload |
| Rendering | One flip-model swap chain per target window; fullscreen triangle + pixel shader for cover cropping and rotation; `Present(1, 0)` |
| Pacing | Frame timestamps aligned to QPC via a high-resolution `CreateWaitableTimerExW`; no new frame, no draw |
| UI | `ID2D1HwndRenderTarget` + DirectWrite, kept separate from the D3D rendering device |
| Threads | UI thread (windows / tray / registry / fullscreen detection) + a single worker thread that owns the D3D11 device, decoder and all swap chains |
| Wallpaper hosting | Wallpaper windows are parented beneath desktop icons via `Progman` / `WorkerW`, with graceful fallbacks and status hints |
| Dependencies | Windows system libraries only (d3d11 / dxgi / d3dcompiler / d2d1 / dwrite / Media Foundation / dwmapi, etc.) |

```text
                ┌──────────────── UI thread ─────────────┐
                │  Main window (D2D) · tray · file dialog │
                │  Fullscreen detection · monitor changes · registry │
                └───────────────┬────────────────────────┘
                                │ command queue / status updates
                ┌───────────────▼────────────────────────┐
                │            Worker thread (single)       │
                │  Media Foundation decode → D3D11 render │
                │  frame pacing → wallpaper swap chains ×N + preview swap chain │
                └───────────────┬────────────────────────┘
                                │
        WorkerW / Progman  ◄──  wallpaper windows (one per monitor)
```

### Project structure

```text
build.bat                    vcvars64 + cl.exe, outputs build\LiveWallpaper.exe
src\common.h                 shared includes, ComPtr, logging, monitor enumeration
src\gfx.h / gfx.cpp          D3D11 device, swap chain targets, cover crop math
src\video.h / video.cpp      Media Foundation decoding (hardware / software fallback)
src\wallpaper.h / wallpaper.cpp  wallpaper host lookup and per-monitor window management
src\player.h / player.cpp    worker thread: command queue, pacing, fullscreen pause, status
src\ui.h / ui.cpp            D2D main UI, preview child window, tray, file dialog
src\settings.h / settings.cpp    registry settings and autostart
src\i18n.h / i18n.cpp        UI language (zh / en): string table, system-language detection, Tr()
src\main.cpp                 wWinMain: DPI awareness, single instance, crash dumps, message loop
docs\DESIGN.md               design document and implementation notes (pitfalls)
```

For deeper implementation details (hardware decode pipeline, wallpaper host lookup, fullscreen pause, pitfalls, etc.), see [docs/DESIGN.md](docs/DESIGN.md).

## Build from source

Requires Visual Studio 2022 with the "Desktop development with C++" workload and the Windows SDK. No CMake needed.

```bat
build.bat          :: outputs build\LiveWallpaper.exe (/O2, static CRT)
build.bat debug    :: outputs build\LiveWallpaper_d.exe (with debug info)
```

> `build.bat` expects `C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat`. If Visual Studio is installed elsewhere or in another edition, adjust the `VCVARS` path at the top of the script.

## Known limitations

- Windows 10 / 11 x64 only.
- The wallpaper is silent — no audio by design.
- Playable formats depend on the Media Foundation codecs installed on your system; HEVC, for example, may require the system extension.
- On GPU device loss / driver reset, playback stops with a status message instead of recovering automatically.
- Deliberately minimal: no playlists, scaling-mode switch, audio or transition effects.

## License

[MIT](LICENSE) © 2026 zhouyingchengyyds

If you find this project useful, a star is greatly appreciated.
