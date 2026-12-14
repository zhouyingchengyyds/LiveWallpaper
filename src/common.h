#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <wrl/client.h>
#include <d3d11_4.h>
#include <dxgi1_3.h>
#include <d3dcompiler.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <d2d1_3.h>
#include <dwrite_3.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shellapi.h>

#include <cstdarg>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

// 窗口类名（主窗口 / 预览子窗口 / 壁纸窗口）
constexpr const wchar_t* kMainClass = L"LiveWallpaperMain";
constexpr const wchar_t* kPreviewClass = L"LiveWallpaperPreview";
constexpr const wchar_t* kHostClass = L"LiveWallpaperHost";

// 图标资源 ID（见 src/app.rc）
#define IDI_APPICON 101

// 自定义消息
constexpr UINT WM_APP_PLAYER_STATUS = WM_APP + 10;  // lParam: PlayerStatus*（接收方负责 delete）
constexpr UINT WM_APP_TRAY = WM_APP + 11;           // 托盘图标回调

struct MonitorInfo {
    HMONITOR hMon = nullptr;
    RECT rc = {};  // 屏幕物理像素（虚拟桌面坐标）
    bool primary = false;
};

std::vector<MonitorInfo> EnumMonitors();
bool SameMonitors(const std::vector<MonitorInfo>& a, const std::vector<MonitorInfo>& b);

// 诊断日志：OutputDebugString + %TEMP%\LiveWallpaper.log
inline void Log(const wchar_t* fmt, ...)
{
    wchar_t buf[512] = {};
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, args);
    va_end(args);
    OutputDebugStringW(buf);

    wchar_t path[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, path) == 0) return;
    wcscat_s(path, L"LiveWallpaper.log");
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    char utf8[1200] = {};
    int len = WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8, (int)sizeof(utf8) - 2, nullptr, nullptr);
    if (len > 0) {
        utf8[len - 1] = '\r';
        utf8[len] = '\n';
        DWORD written = 0;
        WriteFile(file, utf8, (DWORD)(len + 1), &written, nullptr);
    }
    CloseHandle(file);
}
