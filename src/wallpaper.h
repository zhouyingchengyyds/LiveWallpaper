#pragma once

#include "common.h"

struct WallpaperWin {
    HWND hwnd = nullptr;
    RECT rc = {};  // 所在显示器的屏幕矩形
};

// 查找壁纸宿主窗口（Progman / WorkerW），失败返回 nullptr
HWND FindWallpaperHost();

// 每个显示器一个壁纸窗口，只负责 HWND，不涉及 D3D
class WallpaperManager {
public:
    // host 为 nullptr 时降级为独立顶层窗口（会盖住桌面图标）
    bool Start(HWND host, const std::vector<MonitorInfo>& monitors);
    void Stop();

    bool IsRunning() const { return !wins.empty(); }
    bool IsTopLevelFallback() const { return topLevel; }
    HWND Host() const { return host; }
    const std::vector<WallpaperWin>& Windows() const { return wins; }

private:
    HWND CreateWin(const MonitorInfo& m);

    std::vector<WallpaperWin> wins;
    HWND host = nullptr;
    bool topLevel = false;
};
