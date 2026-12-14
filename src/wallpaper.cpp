#include "wallpaper.h"

#include <algorithm>

namespace {

bool g_hostClassRegistered = false;

LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_NCHITTEST:
        return HTTRANSPARENT;  // 不拦截桌面鼠标消息
    case WM_ERASEBKGND:
        return 1;  // 内容由交换链负责，避免闪烁
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void EnsureHostClass()
{
    if (g_hostClassRegistered) return;
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &HostWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kHostClass;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    g_hostClassRegistered = RegisterClassExW(&wc) != 0;
}

// 取 Z 序上紧随桌面图标层之后的那一个顶层 WorkerW
HWND FindWorkerWBelowIcons()
{
    HWND result = nullptr;
    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            if (FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr)) {
                HWND worker = FindWindowExW(nullptr, hwnd, L"WorkerW", nullptr);
                if (worker) {
                    *(HWND*)lParam = worker;
                    return FALSE;
                }
            }
            return TRUE;
        },
        (LPARAM)&result);
    return result;
}

}  // namespace

std::vector<MonitorInfo> EnumMonitors()
{
    std::vector<MonitorInfo> out;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR hMon, HDC, LPRECT, LPARAM lParam) -> BOOL {
            MONITORINFO mi = {sizeof(mi)};
            if (!GetMonitorInfoW(hMon, &mi)) return TRUE;
            MonitorInfo info;
            info.hMon = hMon;
            info.rc = mi.rcMonitor;
            info.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
            ((std::vector<MonitorInfo>*)lParam)->push_back(info);
            return TRUE;
        },
        (LPARAM)&out);

    // 主显示器排在最前
    std::stable_partition(out.begin(), out.end(), [](const MonitorInfo& m) { return m.primary; });
    return out;
}

bool SameMonitors(const std::vector<MonitorInfo>& a, const std::vector<MonitorInfo>& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].hMon != b[i].hMon || !EqualRect(&a[i].rc, &b[i].rc)) return false;
    }
    return true;
}

HWND FindWallpaperHost()
{
    HWND progman = FindWindowW(L"Progman", nullptr);
    // 开机自启时桌面进程可能还没起来，交给调用方稍后重试
    if (!progman) return nullptr;

    // Win11 布局：Progman 下已经有一个全屏 WorkerW 子窗口承载壁纸，图标层在它之上
    HWND childWorker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
    if (childWorker) return childWorker;

    // 经典布局：让 Progman 生成承载壁纸的 WorkerW（必须用 SendMessageTimeout，避免 Progman 卡死）
    DWORD_PTR result = 0;
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &result);
    HWND host = FindWorkerWBelowIcons();
    if (!host) {
        SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &result);
        host = FindWorkerWBelowIcons();
    }
    if (host) return host;

    // 图标层都还没建出来，说明 Shell 尚未初始化完成：不要急着挂载，否则会挂到错误位置
    if (!FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr)) return nullptr;

    return progman;  // 最后回退：直接挂到 Progman 并置于最底
}

bool WallpaperManager::Start(HWND host_, const std::vector<MonitorInfo>& monitors)
{
    Stop();
    // 桌面尚未就绪（没有 Progman/WorkerW）时不创建任何窗口，交由调用方重试；
    // 否则会退化成盖住桌面图标的顶层窗口
    if (!host_ || monitors.empty()) {
        Log(L"[wallpaper] host not ready (%p), defer", host_);
        return false;
    }
    EnsureHostClass();

    host = host_;
    topLevel = false;
    for (const MonitorInfo& m : monitors) {
        HWND hwnd = CreateWin(m);
        if (!hwnd) continue;
        WallpaperWin w;
        w.hwnd = hwnd;
        w.rc = m.rc;
        wins.push_back(w);
    }
    Log(L"[wallpaper] start host=%p topLevel=%d windows=%u", host, topLevel ? 1 : 0, (unsigned)wins.size());
    if (wins.empty()) {
        host = nullptr;
        topLevel = false;
        return false;
    }
    return true;
}

void WallpaperManager::Stop()
{
    Log(L"[wallpaper] stop windows=%u", (unsigned)wins.size());
    for (WallpaperWin& w : wins) {
        if (w.hwnd && IsWindow(w.hwnd)) DestroyWindow(w.hwnd);
    }
    wins.clear();
    host = nullptr;
    topLevel = false;
}

HWND WallpaperManager::CreateWin(const MonitorInfo& m)
{
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    RECT rc = m.rc;
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;

    HWND hwnd = nullptr;
    if (host && !topLevel) {
        // 父窗口客户区坐标与屏幕坐标不一致，需要换算
        MapWindowPoints(nullptr, host, (LPPOINT)&rc, 2);
        hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kHostClass, L"", WS_CHILD | WS_VISIBLE,
                               rc.left, rc.top, width, height, host, nullptr, hInst, nullptr);
    } else {
        hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kHostClass, L"", WS_POPUP | WS_VISIBLE,
                               rc.left, rc.top, width, height, nullptr, nullptr, hInst, nullptr);
    }
    if (hwnd) SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return hwnd;
}
