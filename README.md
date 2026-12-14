<div align="center">

# LiveWallpaper · 动态壁纸

**超轻量原生 Windows 动态视频壁纸工具**

单文件 260 KB · 零第三方依赖 · 硬件解码 · 原生 C++17

[![Release](https://img.shields.io/github/v/release/zhouyingchengyyds/LiveWallpaper?style=flat-square&color=2ea44f)](https://github.com/zhouyingchengyyds/LiveWallpaper/releases/latest)
[![License](https://img.shields.io/github/license/zhouyingchengyyds/LiveWallpaper?style=flat-square)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20x64-0078D6?style=flat-square)](https://github.com/zhouyingchengyyds/LiveWallpaper/releases/latest)
[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square)](https://github.com/zhouyingchengyyds/LiveWallpaper)
[![Dependencies](https://img.shields.io/badge/dependencies-none-brightgreen?style=flat-square)](https://github.com/zhouyingchengyyds/LiveWallpaper)

[下载使用](#下载使用) · [特性](#特性) · [工作原理](#工作原理) · [从源码构建](#从源码构建) · [English](#english)

</div>

---

## 简介

LiveWallpaper 是一个 Windows 桌面动态壁纸小工具：选一个本地视频，把它铺满桌面作为动态壁纸，位于桌面图标之下，不影响正常操作。

它刻意不走 Electron / WPF / WebView2 的路线，而是纯原生 **C++17 + Win32 + Direct3D 11 + Media Foundation**：

- **一个 260 KB 的 exe** 就是全部程序，静态链接 CRT，无运行时、无安装包、无第三方库；
- **解码与渲染全程在 GPU 上完成**，空闲或全屏游戏时自动停下，几乎不占资源；
- **显卡选择权完全交给 Windows**，可以用系统自带的「图形首选项」决定它跑在核显还是独显上。

## 特性

- **视频当壁纸** —— 支持 MP4 / MKV / AVI / WMV / MOV / WebM / M4V / MPG / TS / FLV 等（具体取决于系统已安装的 Media Foundation 解码器），按比例裁切铺满（cover），不打乱桌面图标。
- **硬件解码** —— Media Foundation Source Reader + D3D11 Video Processor，NV12 解码后直接在 GPU 上转 BGRA，零拷贝进渲染管线；硬解不可用时自动回退到软件解码。
- **显卡由系统决定** —— 不枚举适配器、不锁定显卡，遵循「设置 → 系统 → 屏幕 → 图形」里的核显 / 独显首选项。
- **多显示器** —— 每个显示器一个独立壁纸窗口，各自按自己的宽高比裁切铺满。
- **所见即所得预览** —— 软件内预览走同一条渲染管线，不截屏、不读屏，只取显示器宽高比渲染；预览框里看到的裁剪效果就是桌面上的最终效果。
- **全屏自动暂停** —— 检测到全屏游戏 / 全屏视频 / 演示模式时自动暂停解码与渲染，退出全屏后自动恢复，不追帧、不卡顿。
- **按帧精确节拍** —— 用高精度可等待定时器对齐视频帧时间戳，只有拿到新帧才绘制和呈现。
- **静音** —— 只选视频流，不接音频设备。
- **托盘常驻** —— 关闭主窗口时隐藏到系统托盘，托盘菜单可随时唤出或退出。
- **开机自启** —— 一键开关，`--autostart` 静默启动并自动恢复上一次的壁纸。
- **原生深色界面** —— Direct2D + DirectWrite 自绘，适配高 DPI（Per-Monitor V2）与深色标题栏。
- **自动恢复** —— 重启资源管理器（Explorer）或修改分辨率 / 显示器布局后，自动重新挂载壁纸并重建交换链。

## 下载使用

前往 [Releases](https://github.com/zhouyingchengyyds/LiveWallpaper/releases/latest) 下载 `LiveWallpaper.exe`，双击即可运行，无需安装。

1. 点击「选择视频」挑一个本地视频，预览框会按所选显示器的宽高比实时预览；
2. 多显示器时在预览框下方切换目标显示器；
3. 点击「应用为壁纸」，视频就会在桌面图标下方播放；
4. 需要的话打开「开机自启」开关；
5. 点击「停止壁纸」即可恢复静态桌面。

配置保存在注册表 `HKCU\Software\LiveWallpaper\Settings`，自启项写入 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`，没有其他残留。遇到问题时诊断日志位于 `%TEMP%\LiveWallpaper.log`。

**系统要求**：Windows 10 / 11 x64。

## 工作原理

| 维度 | 方案 |
|---|---|
| 语言 / 构建 | C++17，Win32，MSVC 静态运行时（`/MT`），`build.bat` 一键编译 |
| 解码 | `IMFSourceReader` + `IMFDXGIDeviceManager` 硬解，`ID3D11VideoProcessor` 输出 BGRA；回退路径为软件解码 RGB32 上传 |
| 渲染 | 每个目标窗口一个 flip-model 交换链；全屏三角形 + 像素着色器完成 cover 裁剪与旋转；`Present(1, 0)` |
| 节拍 | 按帧时间戳对齐 QPC，`CreateWaitableTimerExW` 高精度定时；无新帧不绘制 |
| 界面 | `ID2D1HwndRenderTarget` + DirectWrite 自绘，与 D3D 渲染设备分离 |
| 线程 | UI 线程（窗口 / 托盘 / 注册表 / 全屏检测）+ 单个工作线程（独占 D3D11 设备、解码器与全部交换链） |
| 壁纸挂载 | 通过 `Progman` / `WorkerW` 将壁纸窗口挂到桌面图标之下；失败时逐级降级并提示 |
| 依赖 | 仅 Windows 自带系统库（d3d11 / dxgi / d3dcompiler / d2d1 / dwrite / Media Foundation / dwmapi 等） |

```text
                ┌──────────────── UI 线程 ────────────────┐
                │  主窗口（D2D 自绘） · 托盘 · 文件对话框    │
                │  全屏检测 · 显示器变化 · 注册表设置        │
                └───────────────┬────────────────────────┘
                                │ 命令队列 / 状态回传
                ┌───────────────▼────────────────────────┐
                │            工作线程（唯一）              │
                │  Media Foundation 解码 → D3D11 渲染      │
                │  帧节拍对齐 → 壁纸交换链 ×N + 预览交换链   │
                └───────────────┬────────────────────────┘
                                │
        WorkerW / Progman  ◄── 壁纸窗口（每个显示器一个）
```

### 项目结构

```text
build.bat                    vcvars64 + cl.exe，输出 build\LiveWallpaper.exe
src\common.h                 公共头文件、ComPtr、日志、显示器枚举
src\gfx.h / gfx.cpp          D3D11 设备、交换链目标、cover 裁剪计算
src\video.h / video.cpp      Media Foundation 解码（硬解 / 软解回退）
src\wallpaper.h / wallpaper.cpp  壁纸宿主窗口查找与每显示器壁纸窗口管理
src\player.h / player.cpp    工作线程：命令队列、节拍、全屏暂停、状态回传
src\ui.h / ui.cpp            D2D 主界面、预览子窗口、托盘、文件对话框
src\settings.h / settings.cpp    注册表配置与开机自启
src\main.cpp                 wWinMain：DPI 感知、单实例、崩溃转储、消息循环
docs\视频壁纸软件实现计划.md    完整设计文档与踩坑记录
```

更多实现细节（硬件解码管线、壁纸宿主查找、全屏暂停、踩坑点等）见 [docs/视频壁纸软件实现计划.md](docs/视频壁纸软件实现计划.md)。

## 从源码构建

需要 Visual Studio 2022（勾选「使用 C++ 的桌面开发」）与 Windows SDK。无需 CMake。

```bat
build.bat          :: 生成 build\LiveWallpaper.exe（/O2，静态 CRT）
build.bat debug    :: 生成 build\LiveWallpaper_d.exe（带调试信息）
```

> `build.bat` 默认使用 `C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat`；如果 Visual Studio 装在其它位置或版本不同，改一下脚本顶部的 `VCVARS` 路径即可。

## 已知限制

- 仅支持 Windows 10 / 11 x64。
- 壁纸静音，不接入音频（设计如此）。
- 可播放格式取决于系统已有的 Media Foundation 解码器，例如 HEVC 可能需要安装系统扩展。
- 显卡驱动重置 / 设备丢失时停止播放并在状态栏提示，不会自动恢复。
- 功能保持克制：不做播放列表、缩放模式切换、音频、过渡动画等。

## English

**LiveWallpaper** is a tiny native Windows live video wallpaper app: pick a local video and play it behind your desktop icons as a hardware-accelerated wallpaper.

- Single ~260 KB executable, zero third-party dependencies, static CRT — built with C++17, Win32, Direct3D 11 and Media Foundation.
- Hardware decoding via Media Foundation + D3D11 Video Processor with automatic software fallback; playback pacing aligned to frame timestamps.
- Uses the default DXGI adapter, so Windows' own "Graphics settings" (integrated vs. dedicated GPU) are respected.
- Per-monitor wallpaper windows with cover cropping, WYSIWYG in-app preview, auto-pause on fullscreen apps, tray icon, autostart, Explorer-restart / resolution-change recovery.
- Download the prebuilt `LiveWallpaper.exe` from [Releases](https://github.com/zhouyingchengyyds/LiveWallpaper/releases/latest), or build from source with `build.bat` (Visual Studio 2022 + Windows SDK).

## License

[MIT](LICENSE) © 2026 zhouyingchengyyds

如果这个项目对你有帮助，欢迎点个 Star 支持一下。
