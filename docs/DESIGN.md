# Live Video Wallpaper — Implementation Plan

## Context

A small Windows desktop utility: pick a video (MP4 and more) and use it as a live desktop wallpaper, with autostart, an in-app preview of the real result, a clean and simple UI, and no unnecessary features. Two core constraints:

1. **Minimal resource usage** → skip Electron / WPF / WebView2; use native C++ + Win32 + D3D11 + Media Foundation with zero third-party dependencies.
2. **The GPU choice belongs to Windows** → the device must go through the normal DXGI default-adapter flow. **Do not** use `EnumAdapters` / `EnumAdapterByGpuPreference` to enumerate adapters and hard-pick one, so the user can later assign this app to the iGPU or dGPU in Settings → System → Display → Graphics.

Confirmed design decisions:
- One independent wallpaper window per monitor, each cover-cropped to fill its own screen.
- The in-app preview **does not** capture or read the screen; it only uses the monitor dimensions (aspect ratio) and renders through the same pipeline, so the crop seen in the preview equals the final result on that monitor.
- When a fullscreen app (game / fullscreen video) is detected, decoding and rendering pause automatically and resume when it exits fullscreen.
- The wallpaper is muted and never touches audio devices (video stream only).

Environment: MSVC 14.43.34808 + Windows SDK 10.0.22621.0, `vcvars64.bat` available; **no cmake/ninja**, hence `build.bat` (vcvars64 + cl.exe). The test machine had an NVIDIA RTX 3070 + AMD Radeon iGPU, useful for verifying the graphics preference; any local MP4 clip works as test material.

## Technical Approach

| Area | Approach |
|---|---|
| Language / build | C++17, Win32, static CRT (`/MT`), outputs a single `LiveWallpaper.exe` |
| Graphics device | `D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT \| D3D11_CREATE_DEVICE_BGRA_SUPPORT, ...)`; factory via `IDXGIDevice::GetAdapter() → GetParent(IID_IDXGIFactory2)`; if VIDEO_SUPPORT returns `E_INVALIDARG`, retry without that flag |
| Decoding | `IMFSourceReader` + `IMFDXGIDeviceManager::ResetDevice(the same D3D11 device)` → hardware decoding; select only `MF_SOURCE_READER_FIRST_VIDEO_STREAM`; output NV12; zero-copy `IMFDXGIBuffer::GetResource` → `ID3D11Texture2D`; on failure fall back to RGB32 + single DYNAMIC texture upload |
| Rendering | One swap chain per target window (`DXGI_SWAP_EFFECT_FLIP_DISCARD` first, falling back to `DXGI_SWAP_EFFECT_DISCARD`); `SV_VertexID` fullscreen triangle + pixel shader doing cover crop and YUV→RGB; RTV created only on create/rebuild, never per frame |
| Threads | UI thread (HWND / D2D / tray / registry / fullscreen detection) + **one** worker thread (exclusively owns the D3D11 device, context, IMFSourceReader and all swap chain Draw/Present calls) |
| Pacing | Align frame timestamps to QPC, wait with `CreateWaitableTimerExW(..., CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)`; `Present(1,0)`; **only Draw+Present when ReadSample returns a new frame**; when paused or without targets, decoding and rendering are left completely alone |
| UI | `ID2D1HwndRenderTarget` + DirectWrite custom-drawn dark UI (deliberately separate from GfxDevice to avoid D2D/D3D interop); the preview area is a child window of the main window with its own swap chain |
| Configuration | `HKCU\Software\LiveWallpaper\Settings` (last video path, autostart toggle, UI language); autostart writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` = `"<exe>" --autostart` |

UI elements: title, preview box, monitor selector (multi-monitor), three buttons (Choose Video / Apply Wallpaper / Stop Wallpaper), Start with Windows toggle, a language toggle in the top-right corner, and one status line (hardware/software decoding, resolution, paused state, error messages). Closing the window hides it to the tray; tray menu: Show Window / Exit. `--autostart` restores the last wallpaper directly and only leaves a tray icon. File picking uses `IFileOpenDialog` (mp4/mkv/avi/wmv/mov/webm filter, whatever MF supports).

## File Layout

```text
build.bat                    vcvars64 + cl.exe, /O2 /MT /std:c++17, outputs build\LiveWallpaper.exe
src\common.h                 shared includes (d3d11_4.h / dxgi1_3.h / mf* / d2d1_3.h / dwrite_3.h / dwmapi.h),
                             ComPtr alias, Log, MonitorInfo, EnumMonitors()
src\gfx.h / gfx.cpp          GfxDevice (default-adapter device, factory, shaders, constant buffer, sampler),
                             SwapChainTarget (HWND ↔ swap chain, Draw, Present, Resize/rebuild),
                             ComputeCover(srcW,srcH,PAR,rotation,dstW,dstH)
src\video.h / video.cpp      VideoSource (Open/ReadNext/SeekToStart/close, NV12 negotiation, RGB32 fallback),
                             VideoFrame (texture access, Y/UV SRVs, SRV cache, Release)
src\wallpaper.h / wallpaper.cpp  FindWallpaperHost() (Progman 0x052C + WorkerW lookup + fallback),
                             WallpaperManager (one wallpaper HWND per monitor, monitor-set sync)
src\player.h / player.cpp    worker thread: command queue (OpenFile / Set·ClearWallpaperTargets /
                             Set·ClearPreviewTarget / SetPaused / Shutdown), pacing, fullscreen pause,
                             posts PlayerStatus back to the UI (PostMessage)
src\ui.h / ui.cpp            main window (DWM dark title bar + rounded corners), D2D drawing & hit testing,
                             preview child window, monitor selector, file dialog, tray icon & menu,
                             TaskbarCreated / WM_DISPLAYCHANGE / 1 s timer
src\settings.h / settings.cpp    LoadSettings / SaveSettings / Get·SetAutostart (registry)
src\i18n.h / i18n.cpp        UI language (zh / en): string table, system-language detection, Tr()
src\main.cpp                 wWinMain: DPI awareness, single instance, command line, COM/MF init, message loop
```

## Key Implementation Notes (Pitfalls)

1. **Define 4 GUIDs yourself** (`mfreadwrite.h` only declares them via `EXTERN_GUID`; mfuuid.lib does not export them, so using them directly gives LNK2019; do not use `INITGUID` either, as it conflicts with mfuuid.lib): `MF_SOURCE_READER_D3D_MANAGER`, `MF_SOURCE_READER_DISABLE_DXVA`, `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING`, `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS`. `MF_MT_*` / `MFVideoFormat_NV12` / `MFVideoFormat_RGB32` etc. are in mfuuid.lib and can be used directly.
2. **`ID3D11Multithread` lives in `d3d11_4.h`**. MF hardware decoding reuses the immediate context; after creating the device, call `ctx.As(&mt) → SetMultithreadProtected(TRUE)`.
3. **NV12 plane split**: `DXGI_FORMAT_NV12` is not a valid SRV format by itself; create two SRVs, `R8_UNORM` (Y) and `R8G8_UNORM` (UV); the UV view has the same dimensions as the texture and the shader samples it with the **same uv**; handle texture-array slices via `GetSubresourceIndex`. The SRV cache is keyed by texture pointer, **holds a strong reference to the texture**, and has a capacity of 2–3 (filling the decoder output buffer pool will deadlock).
4. **Sample release order**: release `IMFSample` only after `Present()` returns.
5. **Cover crop is computed on the CPU, sampled once on the GPU**: `srcAspect = srcW*PAR/srcH`, `dstAspect = dstW/dstH`, derive uvScale/uvOffset; handle `MF_MT_VIDEO_ROTATION` first (90/270 swap width/height and rotate uv), then compute cover. Pick the YUV matrix from `MF_MT_YUV_MATRIX` (BT.709 / BT.601); when absent, use BT.709 for height ≥ 720.
6. **Preview = the same pipeline**: the preview child window takes the largest inscribed rectangle of the target monitor's aspect ratio within the available area; `ComputeCover` depends only on aspect ratio, so the preview shows the final crop. A single `ReadSample` walks the wallpaper targets + preview target, so the preview never triggers extra decoding; when the main window is hidden, `ClearPreviewTarget`.
7. **Attaching the wallpaper window**: `SendMessageTimeoutW(Progman, 0x052C, ...)` (try `0,0` first, then `0xD,0x1` on failure) → `EnumWindows` finds the top-level window with a `SHELLDLL_DefView` child, take the top-level `WorkerW` after it (lower in Z order) as parent; fall back to Progman, then to an independent top-level window with `SetWindowPos(HWND_BOTTOM)` + a status hint. Window style `WS_CHILD|WS_VISIBLE`, `WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW`; **do not** use `WS_EX_LAYERED` / `WS_EX_NOREDIRECTIONBITMAP`; position via `MapWindowPoints(screen → parent client)`; `WM_NCHITTEST` returns `HTTRANSPARENT`; `WM_ERASEBKGND`/`WM_PAINT` return immediately.
8. **Explorer restart / display changes**: `TaskbarCreated` and `WM_DISPLAYCHANGE` (plus a 1 s timer recheck) → first have the worker clear its swap chains (wait for ack), then destroy old HWNDs, find the host again, and recreate windows and swap chains (rebuild the swap chain on size changes; fewer pitfalls than `ResizeBuffers`).
9. **Fullscreen pause**: UI thread 1 s timer calls `SHQueryUserNotificationState`; `QUNS_BUSY` / `QUNS_RUNNING_D3D_FULL_SCREEN` / `QUNS_PRESENTATION_MODE` / `QUNS_NOT_PRESENT` → `SetPaused(true)`, otherwise `false`; on resume reset the clock base (`t0 = now - lastTs`) to avoid a burst of catch-up frames.
10. **`DXGI_STATUS_OCCLUDED` is not an error**: when fully occluded, `Sleep(200)` to avoid spinning. `DXGI_ERROR_DEVICE_REMOVED` in v1 just stops the wallpaper and reports it.
11. **Libraries**: `d3d11 dxgi d3dcompiler mfplat mf mfreadwrite mfuuid d2d1 dwrite dwmapi uxtheme shell32 ole32 oleaut32 user32 gdi32`; all IIDs come from `__uuidof`/`IID_PPV_ARGS`, so dxguid.lib is not needed; HLSL lives inline in `gfx.cpp` and is compiled at runtime with `D3DCompile`; DPI via `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`, no manifest.

## Explicitly Out of Scope

No adapter enumeration to pick a GPU; no third-party libraries (ffmpeg / libmpv / ImGui / SDL); no CMake; no audio; no Mica (dark title bar + D2D solid background is enough); no frame-latency waitable object in v1 (measure `Present(1,0)` first); no automatic device-lost recovery; no split decode/render threads; no playlists, scaling-mode options, GPU usage panel, transition animations or auto-update.

## Verification

1. `build.bat` compiles cleanly (watch for LNK2019).
2. Launch → choose a test clip → the preview shows frames; the status line shows "Hardware decoding" + resolution.
3. Click "Apply Wallpaper" → the wallpaper sits beneath desktop icons and icons remain clickable; take a screenshot via PowerShell (`System.Drawing`) to check the UI and the desktop.
4. **Key acceptance check**: Settings → System → Display → Graphics → add the exe and choose "High performance" / "Power saving" → restart the app → the "GPU engine" column in Task Manager switches from `GPU 0` to `GPU 1`, proving the app does not pick the GPU itself.
5. Fullscreen video / fullscreen window → wallpaper pauses and GPU usage drops to zero; exiting fullscreen resumes without catch-up frames.
6. Toggle autostart → check `reg query "HKCU\Software\Microsoft\Windows\CurrentVersion\Run" /v LiveWallpaper`; run `LiveWallpaper.exe --autostart` to verify it only leaves a tray icon and restores the wallpaper.
7. Restart Windows Explorer in Task Manager → the wallpaper recovers automatically; change the resolution → windows and crop rebuild correctly.
8. A 5-second clip loops without black frames or hangs; long runs show no corruption (SRV cache).
9. UI language: follows the Windows display language on first run; the top-right toggle switches between English and Chinese immediately and persists across restarts (`Language` value in the settings key).
10. After verification, click "Stop Wallpaper" and remove the autostart entry to restore the desktop.
