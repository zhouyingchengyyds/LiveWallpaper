#include "ui.h"

#include <windowsx.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>

namespace {

MainWindow* g_main = nullptr;
UINT g_taskbarCreated = 0;

constexpr DWORD kWindowStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
constexpr float kClientW = 900.0f;
constexpr float kClientH = 620.0f;
constexpr float kMargin = 24.0f;
constexpr float kPreviewTop = 88.0f;
constexpr float kStatusH = 20.0f;
constexpr float kBtnH = 40.0f;
constexpr float kChipH = 30.0f;
constexpr float kGap = 12.0f;

// 从 exe 内嵌资源加载图标（app.rc 里的 IDI_APPICON）
HICON LoadAppIcon(int cx, int cy)
{
    return (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, cx, cy,
                             LR_DEFAULTCOLOR);
}

}  // namespace

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (g_main) return g_main->Handle(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK MainWindow::PreviewWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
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

bool MainWindow::Create(HINSTANCE hInst, bool autostartMode)
{
    g_main = this;
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &MainWindow::WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kMainClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadAppIcon(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    wc.hIconSm = LoadAppIcon(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    wc.style = CS_HREDRAW | CS_VREDRAW;
    if (!RegisterClassExW(&wc)) return false;

    WNDCLASSEXW previewClass = {sizeof(previewClass)};
    previewClass.lpfnWndProc = &MainWindow::PreviewWndProc;
    previewClass.hInstance = hInst;
    previewClass.lpszClassName = kPreviewClass;
    previewClass.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassExW(&previewClass);

    UINT systemDpi = GetDpiForSystem();
    float s = systemDpi / 96.0f;
    RECT rc = {0, 0, (LONG)std::lround(kClientW * s), (LONG)std::lround(kClientH * s)};
    AdjustWindowRectExForDpi(&rc, kWindowStyle, FALSE, 0, systemDpi);

    hwnd = CreateWindowExW(0, kMainClass, L"动态壁纸", kWindowStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                           rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return false;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    ResizeForDpi();
    {
        RECT cr = {};
        GetClientRect(hwnd, &cr);
        Log(L"[ui] created window dpi=%d client=%dx%d thread=%u", (int)dpi, cr.right - cr.left, cr.bottom - cr.top,
            (unsigned)GetCurrentThreadId());
    }

    hPreview = CreateWindowExW(0, kPreviewClass, L"", WS_CHILD, 0, 0, 16, 16, hwnd, nullptr, hInst, nullptr);

    monitors = EnumMonitors();
    settings = LoadSettings();
    videoPath = settings.videoPath;

    if (!CreateRenderTarget()) return false;
    CreateFonts();
    Layout();

    hIcon = LoadAppIcon(GetSystemMetricsForDpi(SM_CXSMICON, (UINT)dpi),
                        GetSystemMetricsForDpi(SM_CYSMICON, (UINT)dpi));
    AddTrayIcon();
    SetTimer(hwnd, 1, 1000, nullptr);

    player.Start(hwnd);

    bool restoreWallpaper = autostartMode && !videoPath.empty() &&
                            GetFileAttributesW(videoPath.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (restoreWallpaper) {
        player.OpenFile(videoPath);
        wantWallpaper = true;
        TryStartWallpaper();
    }

    if (autostartMode && restoreWallpaper) {
        ShowWindow(hwnd, SW_HIDE);
    } else {
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
    }
    return true;
}

// 按窗口实际 DPI 保证客户区恒为 900x620 DIP（不同缩放比例的屏幕上界面大小一致）
void MainWindow::ResizeForDpi()
{
    UINT d = GetDpiForWindow(hwnd);
    dpi = (float)d;
    scale = dpi / 96.0f;

    RECT rc = {0, 0, (LONG)std::lround(kClientW * scale), (LONG)std::lround(kClientH * scale)};
    AdjustWindowRectExForDpi(&rc, kWindowStyle, FALSE, 0, d);
    SetWindowPos(hwnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

bool MainWindow::CreateRenderTarget()
{
    if (!d2d) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.ReleaseAndGetAddressOf())))
            return false;
    }

    RECT rc = {};
    GetClientRect(hwnd, &rc);
    D2D1_RENDER_TARGET_PROPERTIES props =
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                     D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpi, dpi);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps =
        D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top));
    return SUCCEEDED(d2d->CreateHwndRenderTarget(props, hwndProps, rt.ReleaseAndGetAddressOf()));
}

void MainWindow::CreateFonts()
{
    ComPtr<IUnknown> unknown;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   unknown.ReleaseAndGetAddressOf())))
        return;
    if (FAILED(unknown.As(&dw))) return;

    auto create = [this](float size, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align,
                         ComPtr<IDWriteTextFormat>& out) {
        if (FAILED(dw->CreateTextFormat(L"Microsoft YaHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                        DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN",
                                        out.ReleaseAndGetAddressOf())))
            return;
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };

    create(20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtTitle);
    create(12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, fmtSub);
    create(14.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, fmtBtn);
    create(14.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING, fmtLabel);
    create(12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, fmtStatus);
    create(12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, fmtChip);
}

void MainWindow::Layout()
{
    if (!hwnd) return;
    RECT client = {};
    GetClientRect(hwnd, &client);
    float W = (float)(client.right - client.left) / scale;
    float H = (float)(client.bottom - client.top) / scale;
    if (W <= 0.0f || H <= 0.0f) return;

    bool multi = monitors.size() > 1;
    statusTop = H - kMargin - kStatusH;
    float btnTop = statusTop - kGap - kBtnH;
    float chipTop = btnTop - kGap - kChipH;
    float areaBottom = (multi ? chipTop : btnTop) - 16.0f;

    // 预览框按目标显示器的宽高比取最大内接矩形：预览里看到的裁剪结果 = 该屏幕上的最终效果
    float aspect = 16.0f / 9.0f;
    if (!monitors.empty()) {
        int index = (selMonitor >= 0 && selMonitor < (int)monitors.size()) ? selMonitor : 0;
        float mw = (float)(monitors[index].rc.right - monitors[index].rc.left);
        float mh = (float)(monitors[index].rc.bottom - monitors[index].rc.top);
        if (mw > 0.0f && mh > 0.0f) aspect = mw / mh;
    }

    float areaLeft = kMargin;
    float areaTop = kPreviewTop;
    float areaW = W - 2.0f * kMargin;
    float areaH = areaBottom - areaTop;
    if (areaW < 16.0f) areaW = 16.0f;
    if (areaH < 16.0f) areaH = 16.0f;

    float pw = areaW;
    float ph = areaW / aspect;
    if (ph > areaH) {
        ph = areaH;
        pw = areaH * aspect;
    }
    float px = areaLeft + (areaW - pw) * 0.5f;
    float py = areaTop + (areaH - ph) * 0.5f;
    rcPreview = {px, py, px + pw, py + ph};

    previewSize.cx = (LONG)std::lround(pw * scale);
    previewSize.cy = (LONG)std::lround(ph * scale);
    if (hPreview) {
        SetWindowPos(hPreview, nullptr, (int)std::lround(px * scale), (int)std::lround(py * scale), previewSize.cx,
                     previewSize.cy, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    rcBtn[0] = {kMargin, btnTop, kMargin + 116.0f, btnTop + kBtnH};
    rcBtn[1] = {rcBtn[0].right + kGap, btnTop, rcBtn[0].right + kGap + 132.0f, btnTop + kBtnH};
    rcBtn[2] = {rcBtn[1].right + kGap, btnTop, rcBtn[1].right + kGap + 116.0f, btnTop + kBtnH};
    rcSwitch = {W - kMargin - 44.0f, btnTop + 8.0f, W - kMargin, btnTop + 32.0f};
    rcSwitchLabel = {rcSwitch.left - 96.0f, btnTop + 8.0f, rcSwitch.left - 8.0f, btnTop + 32.0f};

    rcChips.clear();
    if (multi) {
        size_t n = monitors.size();
        float available = W - 2.0f * kMargin - 8.0f * (float)(n - 1);
        float chipW = std::min(180.0f, available / (float)n);
        float cx = kMargin;
        for (size_t i = 0; i < n; ++i) {
            rcChips.push_back({cx, chipTop, cx + chipW, chipTop + kChipH});
            cx += chipW + 8.0f;
        }
    }
}

ComPtr<ID2D1SolidColorBrush> MainWindow::Brush(UINT32 rgb, float alpha)
{
    ComPtr<ID2D1SolidColorBrush> brush;
    if (rt) rt->CreateSolidColorBrush(D2D1::ColorF(rgb, alpha), brush.ReleaseAndGetAddressOf());
    return brush;
}

void MainWindow::DrawLabel(const std::wstring& text, IDWriteTextFormat* fmt, const D2D1_RECT_F& rc, UINT32 color)
{
    if (!rt || !fmt || text.empty()) return;
    ComPtr<ID2D1SolidColorBrush> brush = Brush(color);
    if (!brush) return;
    rt->DrawText(text.c_str(), (UINT32)text.length(), fmt, &rc, brush.Get());
}

void MainWindow::Invalidate()
{
    if (hwnd) InvalidateRect(hwnd, nullptr, FALSE);
}

void MainWindow::OnPaint()
{
    if (!rt) return;

    RECT client = {};
    GetClientRect(hwnd, &client);
    float W = (float)(client.right - client.left) / scale;

    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0x1B1B1B));

    DrawLabel(L"动态壁纸", fmtTitle.Get(), {kMargin, 20.0f, W - kMargin, 50.0f}, 0xF2F2F2);
    DrawLabel(SubtitleText(), fmtSub.Get(), {kMargin, 52.0f, W - kMargin, 74.0f}, 0x9A9A9A);

    // 预览框
    {
        ComPtr<ID2D1SolidColorBrush> fill = Brush(0x0F0F0F);
        ComPtr<ID2D1SolidColorBrush> border = Brush(0x333333);
        if (fill && border) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(rcPreview, 6.0f, 6.0f), fill.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(rcPreview, 6.0f, 6.0f), border.Get(), 1.0f);
        }
        if (!hasVideo) DrawLabel(L"选择视频后在此预览实际效果", fmtSub.Get(), rcPreview, 0x6A6A6A);
    }

    // 显示器选择
    for (size_t i = 0; i < rcChips.size(); ++i) {
        bool selected = ((int)i == selMonitor);
        bool hovered = (hover == 4 + (int)i);
        UINT32 fillColor = selected ? 0x2F6FE0 : (hovered ? 0x2E2E2E : 0x262626);
        UINT32 borderColor = selected ? 0x2F6FE0 : 0x3A3A3A;
        ComPtr<ID2D1SolidColorBrush> fill = Brush(fillColor);
        ComPtr<ID2D1SolidColorBrush> border = Brush(borderColor);
        if (fill && border) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(rcChips[i], 8.0f, 8.0f), fill.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(rcChips[i], 8.0f, 8.0f), border.Get(), 1.0f);
        }
        DrawLabel(ChipText(i), fmtChip.Get(), rcChips[i], selected ? 0xFFFFFF : 0xD0D0D0);
    }

    // 按钮
    struct ButtonInfo {
        const wchar_t* text;
        bool primary;
        bool enabled;
    };
    const ButtonInfo buttons[3] = {
        {L"选择视频", false, true},
        {L"应用为壁纸", true, true},
        {L"停止壁纸", false, wantWallpaper},
    };
    for (int i = 0; i < 3; ++i) {
        bool hovered = (hover == i) && buttons[i].enabled;
        bool down = (pressed == i) && buttons[i].enabled;
        UINT32 fillColor;
        UINT32 borderColor;
        UINT32 textColor;
        if (buttons[i].primary) {
            fillColor = down ? 0x2A62C8 : (hovered ? 0x4C8DF5 : 0x3B7EE8);
            borderColor = fillColor;
            textColor = 0xFFFFFF;
        } else {
            fillColor = down ? 0x1F1F1F : (hovered ? 0x333333 : 0x262626);
            borderColor = hovered ? 0x4A4A4A : 0x3A3A3A;
            textColor = buttons[i].enabled ? 0xEDEDED : 0x666666;
        }
        ComPtr<ID2D1SolidColorBrush> fill = Brush(fillColor);
        ComPtr<ID2D1SolidColorBrush> border = Brush(borderColor);
        if (fill && border) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(rcBtn[i], 8.0f, 8.0f), fill.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(rcBtn[i], 8.0f, 8.0f), border.Get(), 1.0f);
        }
        DrawLabel(buttons[i].text, fmtBtn.Get(), rcBtn[i], textColor);
    }

    // 开机自启开关
    {
        bool on = settings.autostart;
        ComPtr<ID2D1SolidColorBrush> track = Brush(on ? 0x3B7EE8 : 0x3A3A3A);
        if (track) rt->FillRoundedRectangle(D2D1::RoundedRect(rcSwitch, 12.0f, 12.0f), track.Get());
        float cx = on ? (rcSwitch.right - 12.0f) : (rcSwitch.left + 12.0f);
        float cy = (rcSwitch.top + rcSwitch.bottom) * 0.5f;
        ComPtr<ID2D1SolidColorBrush> knob = Brush(0xFFFFFF);
        if (knob) rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9.0f, 9.0f), knob.Get());
        DrawLabel(L"开机自启", fmtLabel.Get(), rcSwitchLabel, (hover == 3) ? 0xFFFFFF : 0xD0D0D0);
    }

    DrawLabel(StatusText(), fmtStatus.Get(), {kMargin, statusTop, W - kMargin, statusTop + kStatusH},
              status.error.empty() ? 0x9A9A9A : 0xF87171);

    HRESULT hr = rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        rt.Reset();
        CreateRenderTarget();
    }
}

int MainWindow::HitTest(float x, float y) const
{
    auto inside = [x, y](const D2D1_RECT_F& r) {
        return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
    };
    if (inside(rcSwitch) || inside(rcSwitchLabel)) return 3;
    for (int i = 0; i < 3; ++i) {
        if (i == 2 && !wantWallpaper) continue;
        if (inside(rcBtn[i])) return i;
    }
    for (size_t i = 0; i < rcChips.size(); ++i) {
        if (inside(rcChips[i])) return 4 + (int)i;
    }
    return -1;
}

void MainWindow::OnMouseMove(float x, float y)
{
    int hit = HitTest(x, y);
    if (hit != hover) {
        hover = hit;
        Invalidate();
    }
}

void MainWindow::OnLButtonDown(float x, float y)
{
    pressed = HitTest(x, y);
    if (pressed >= 0) {
        SetCapture(hwnd);
        Invalidate();
    }
}

void MainWindow::OnLButtonUp(float x, float y)
{
    int hit = HitTest(x, y);
    if (pressed >= 0) ReleaseCapture();
    int action = (hit == pressed) ? hit : -1;
    pressed = -1;

    if (action == 0) {
        ChooseVideo();
    } else if (action == 1) {
        ApplyWallpaper();
    } else if (action == 2) {
        StopWallpaper();
    } else if (action == 3) {
        ToggleAutostart();
    } else if (action >= 4) {
        selMonitor = action - 4;
        Layout();
        UpdatePreviewTarget();
    }
    Invalidate();
}

void MainWindow::OnTimer()
{
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&state))) {
        bool busy = (state == QUNS_NOT_PRESENT || state == QUNS_BUSY || state == QUNS_RUNNING_D3D_FULL_SCREEN ||
                     state == QUNS_PRESENTATION_MODE);
        if (busy != pausedByFullscreen) {
            pausedByFullscreen = busy;
            player.SetPaused(busy);
        }
    }

    RefreshMonitors();

    if (!wantWallpaper) return;

    // 桌面（Progman/WorkerW）还没就绪时先不动，等下一拍重试
    HWND host = FindWallpaperHost();
    if (!host) return;

    bool windowOk = wallpaperMgr.IsRunning();
    for (size_t i = 0; windowOk && i < wallpaperMgr.Windows().size(); ++i) {
        if (!IsWindow(wallpaperMgr.Windows()[i].hwnd)) windowOk = false;
    }

    if (!windowOk || host != wallpaperMgr.Host()) {
        Log(L"[ui] wallpaper not mounted, remounting");
        RebuildWallpaper();
        return;
    }

    // 窗口在但交换链没建起来（例如开机时宿主刚就绪）：重新提交渲染目标
    if (!status.wallpaperOn) {
        std::vector<HWND> hwnds;
        for (const WallpaperWin& w : wallpaperMgr.Windows()) hwnds.push_back(w.hwnd);
        player.SetWallpaperTargets(std::move(hwnds));
    }
}

void MainWindow::OnTray(LPARAM lParam)
{
    UINT event = LOWORD((UINT)lParam);
    if (event == WM_LBUTTONDBLCLK) {
        ShowFromTray();
        return;
    }
    if (event != WM_RBUTTONUP && event != WM_CONTEXTMENU) return;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, 1, L"显示主界面");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2, L"退出");

    POINT pt = {};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);

    if (cmd == 1) {
        ShowFromTray();
    } else if (cmd == 2) {
        exiting = true;
        DestroyWindow(hwnd);
    }
}

void MainWindow::OnPlayerStatus(const PlayerStatus& s)
{
    status = s;
    hasVideo = s.opened;

    if (s.deviceLost) {
        // 播放器已释放全部交换链，这里可以安全销毁壁纸窗口
        wantWallpaper = false;
        wallpaperMgr.Stop();
    }

    UpdatePreviewTarget();
    if (wantWallpaper && !wallpaperMgr.IsRunning()) TryStartWallpaper();
    Invalidate();
}

bool MainWindow::PickVideoFile(std::wstring& out)
{
    ComPtr<IFileOpenDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_PPV_ARGS(dialog.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) {
        Log(L"[ui] CoCreateInstance(FileOpenDialog) failed hr=0x%08X", (unsigned)hr);
        return false;
    }

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options)))
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);

    const COMDLG_FILTERSPEC filters[] = {
        {L"视频文件", L"*.mp4;*.mkv;*.avi;*.wmv;*.mov;*.webm;*.m4v;*.mpg;*.mpeg;*.ts;*.flv"},
        {L"所有文件", L"*.*"},
    };
    dialog->SetFileTypes(_countof(filters), filters);
    dialog->SetTitle(L"选择壁纸视频");

    hr = dialog->Show(hwnd);
    if (FAILED(hr)) {
        Log(L"[ui] file dialog Show failed hr=0x%08X", (unsigned)hr);
        return false;
    }

    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.ReleaseAndGetAddressOf()))) return false;

    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) return false;
    out = path;
    CoTaskMemFree(path);
    return true;
}

void MainWindow::ChooseVideo()
{
    std::wstring path;
    if (!PickVideoFile(path)) return;
    videoPath = path;
    settings.videoPath = path;
    SaveSettings(settings);

    // 换视频前先把壁纸与预览的渲染全部停下并释放交换链，
    // 保证 GPU 上不再有旧解码纹理在使用，然后再切换视频源；
    // 切换完成后由状态回调自动恢复壁纸（用户无需再点「应用为壁纸」）
    bool wasWallpaper = wantWallpaper;
    if (wallpaperMgr.IsRunning()) {
        player.ClearWallpaperTargetsSync();
        wallpaperMgr.Stop();
    }
    previewActive = false;
    sentPreviewSize = {};

    // Media Foundation 会异步销毁旧解码器，与新解码器共用设备会让驱动崩溃，
    // 因此换源前整体重建渲染层
    player.RenewGraphics();

    player.OpenFile(path);
    wantWallpaper = wasWallpaper;
    Invalidate();
}

void MainWindow::ApplyWallpaper()
{
    if (!hasVideo && videoPath.empty()) {
        ChooseVideo();
        return;
    }
    wantWallpaper = true;

    // 上次的视频没能打开（例如开机自启时还没准备好）：重新尝试一次
    if (!hasVideo && !videoPath.empty()) player.OpenFile(videoPath);

    // 只有「窗口存在 + 确实在渲染 + 挂在当前正确的宿主下」才算已应用；
    // 否则重建（开机早期可能挂到了错误的宿主）
    HWND host = FindWallpaperHost();
    bool alive = wallpaperMgr.IsRunning() && status.wallpaperOn && host != nullptr && host == wallpaperMgr.Host();
    for (const WallpaperWin& w : wallpaperMgr.Windows()) {
        if (!IsWindow(w.hwnd)) alive = false;
    }
    if (alive) return;

    // 重建前先让工作线程释放交换链，避免旧交换链悬在已销毁的窗口上
    player.ClearWallpaperTargetsSync();
    wallpaperMgr.Stop();
    TryStartWallpaper();
    Invalidate();
}

void MainWindow::StopWallpaper()
{
    wantWallpaper = false;
    player.ClearWallpaperTargetsSync();
    wallpaperMgr.Stop();
}

void MainWindow::ToggleAutostart()
{
    settings.autostart = !settings.autostart;
    SetAutostart(settings.autostart);
    SaveSettings(settings);
}

bool MainWindow::TryStartWallpaper()
{
    if (!wantWallpaper || !hasVideo) return false;

    HWND host = FindWallpaperHost();
    if (!host) return false;  // 桌面还没准备好
    if (!wallpaperMgr.Start(host, monitors)) return false;

    std::vector<HWND> hwnds;
    for (const WallpaperWin& w : wallpaperMgr.Windows()) hwnds.push_back(w.hwnd);
    player.SetWallpaperTargets(std::move(hwnds));
    return true;
}

void MainWindow::RebuildWallpaper()
{
    // 桌面未就绪时保持现状，避免每秒销毁重建导致闪烁
    if (wantWallpaper && !FindWallpaperHost()) return;

    player.ClearWallpaperTargetsSync();
    wallpaperMgr.Stop();
    if (wantWallpaper) TryStartWallpaper();
}

void MainWindow::RefreshMonitors()
{
    std::vector<MonitorInfo> now = EnumMonitors();
    if (SameMonitors(now, monitors)) return;

    monitors = now;
    if (selMonitor >= (int)monitors.size()) selMonitor = 0;
    Layout();
    UpdatePreviewTarget();
    if (wantWallpaper) RebuildWallpaper();
    Invalidate();
}

void MainWindow::UpdatePreviewTarget()
{
    if (!hPreview) return;

    bool show = hasVideo && IsWindowVisible(hwnd);
    if (!show) {
        if (previewActive) {
            player.ClearPreviewTarget();
            previewActive = false;
            sentPreviewSize = {};
        }
        ShowWindow(hPreview, SW_HIDE);
        return;
    }

    Layout();
    ShowWindow(hPreview, SW_SHOW);
    if (!previewActive || sentPreviewSize.cx != previewSize.cx || sentPreviewSize.cy != previewSize.cy) {
        player.SetPreviewTarget(hPreview);
        previewActive = true;
        sentPreviewSize = previewSize;
    }
}

void MainWindow::ShowFromTray()
{
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    UpdatePreviewTarget();
}

void MainWindow::HideToTray()
{
    ShowWindow(hwnd, SW_HIDE);
    if (previewActive) {
        player.ClearPreviewTarget();
        previewActive = false;
        sentPreviewSize = {};
    }
    ShowWindow(hPreview, SW_HIDE);
}

void MainWindow::AddTrayIcon()
{
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = hIcon;
    wcscpy_s(nid.szTip, L"动态壁纸");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

std::wstring MainWindow::SubtitleText() const
{
    if (videoPath.empty()) return L"选择一个视频，预览后应用到桌面";
    size_t pos = videoPath.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? videoPath : videoPath.substr(pos + 1);
}

std::wstring MainWindow::StatusText() const
{
    if (!status.error.empty()) return status.error;
    if (!status.opened) return L"未选择视频";

    wchar_t buf[256] = {};
    swprintf_s(buf, L"%s · %u×%u · %s", status.hardware ? L"硬件解码" : L"软件解码", status.srcW, status.srcH,
               status.paused ? L"已暂停（全屏程序运行中）"
                             : (status.wallpaperOn ? L"壁纸运行中" : L"仅预览"));
    return buf;
}

std::wstring MainWindow::ChipText(size_t index) const
{
    if (index >= monitors.size()) return {};
    const RECT& rc = monitors[index].rc;
    wchar_t buf[128] = {};
    swprintf_s(buf, L"显示器 %u · %d×%d", (unsigned)(index + 1), rc.right - rc.left, rc.bottom - rc.top);
    return buf;
}

LRESULT MainWindow::Handle(HWND h, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == g_taskbarCreated && g_taskbarCreated != 0) {
        // Explorer 重启：托盘图标需要重新注册，壁纸宿主窗口也要重新挂载
        AddTrayIcon();
        RebuildWallpaper();
        return 0;
    }

    switch (msg) {
    case WM_SIZE: {
        RECT cr = {};
        GetClientRect(hwnd, &cr);
        if (rt) {
            rt->Resize(D2D1::SizeU(cr.right - cr.left, cr.bottom - cr.top));
        }
        Layout();
        return 0;
    }
        if (rt) {
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            rt->Resize(D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top));
        }
        Layout();
        return 0;

    case WM_DPICHANGED: {
        RECT* suggested = (RECT*)lParam;
        if (suggested) {
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ResizeForDpi();
        Log(L"[ui] WM_DPICHANGED dpi=%d", (int)dpi);
        rt.Reset();
        CreateRenderTarget();
        Layout();
        Invalidate();
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        OnPaint();
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        OnMouseMove(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale);
        return 0;
    }

    case WM_MOUSELEAVE:
        hover = -1;
        pressed = -1;
        Invalidate();
        return 0;

    case WM_LBUTTONDOWN:
        OnLButtonDown(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale);
        return 0;

    case WM_LBUTTONUP:
        OnLButtonUp(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale);
        return 0;

    case WM_TIMER:
        OnTimer();
        return 0;

    case WM_DISPLAYCHANGE:
        RefreshMonitors();
        return 0;

    case WM_APP_PLAYER_STATUS: {
        PlayerStatus* s = (PlayerStatus*)lParam;
        if (s) {
            OnPlayerStatus(*s);
            delete s;
        }
        return 0;
    }

    case WM_APP_TRAY:
        OnTray(lParam);
        return 0;

    case WM_CLOSE:
        if (!exiting) {
            HideToTray();
            return 0;
        }
        break;

    case WM_DESTROY:
        KillTimer(hwnd, 1);
        player.Stop();
        wallpaperMgr.Stop();
        {
            NOTIFYICONDATAW nid = {};
            nid.cbSize = sizeof(nid);
            nid.hWnd = hwnd;
            nid.uID = 1;
            Shell_NotifyIconW(NIM_DELETE, &nid);
        }
        if (hIcon) {
            DestroyIcon(hIcon);
            hIcon = nullptr;
        }
        rt.Reset();
        d2d.Reset();
        dw.Reset();
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }

    return DefWindowProcW(h, msg, wParam, lParam);
}
