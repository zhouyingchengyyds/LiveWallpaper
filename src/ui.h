#pragma once

#include "common.h"
#include "player.h"
#include "settings.h"
#include "wallpaper.h"

// 主窗口：D2D 自绘界面 + 预览子窗口 + 托盘图标
class MainWindow {
public:
    bool Create(HINSTANCE hInst, bool autostartMode);
    HWND Hwnd() const { return hwnd; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK PreviewWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateRenderTarget();
    void CreateFonts();
    void ResizeForDpi();
    void Layout();
    void OnPaint();
    void Invalidate();
    void DrawLabel(const std::wstring& text, IDWriteTextFormat* fmt, const D2D1_RECT_F& rc, UINT32 color);
    ComPtr<ID2D1SolidColorBrush> Brush(UINT32 rgb, float alpha = 1.0f);

    int HitTest(float x, float y) const;
    void OnMouseMove(float x, float y);
    void OnLButtonDown(float x, float y);
    void OnLButtonUp(float x, float y);
    void OnTimer();
    void OnTray(LPARAM lParam);
    void OnPlayerStatus(const PlayerStatus& s);

    void ChooseVideo();
    void ApplyWallpaper();
    void StopWallpaper();
    void ToggleAutostart();
    void ToggleLanguage();
    bool PickVideoFile(std::wstring& out);
    bool TryStartWallpaper();
    void RebuildWallpaper();
    void RefreshMonitors();
    void UpdatePreviewTarget();
    void ShowFromTray();
    void HideToTray();
    void AddTrayIcon();
    void UpdateTrayTip();

    std::wstring SubtitleText() const;
    std::wstring StatusText() const;
    std::wstring ChipText(size_t index) const;

    HWND hwnd = nullptr;
    HWND hPreview = nullptr;
    Player player;
    WallpaperManager wallpaperMgr;
    AppSettings settings;

    std::vector<MonitorInfo> monitors;
    int selMonitor = 0;
    bool wantWallpaper = false;
    bool hasVideo = false;
    bool previewActive = false;
    bool pausedByFullscreen = false;
    bool exiting = false;
    SIZE previewSize = {};
    SIZE sentPreviewSize = {};
    std::wstring videoPath;
    PlayerStatus status;

    ComPtr<ID2D1Factory> d2d;
    ComPtr<ID2D1HwndRenderTarget> rt;
    ComPtr<IDWriteFactory> dw;
    ComPtr<IDWriteTextFormat> fmtTitle;
    ComPtr<IDWriteTextFormat> fmtSub;
    ComPtr<IDWriteTextFormat> fmtBtn;
    ComPtr<IDWriteTextFormat> fmtLabel;
    ComPtr<IDWriteTextFormat> fmtStatus;
    ComPtr<IDWriteTextFormat> fmtChip;

    float dpi = 96.0f;
    float scale = 1.0f;
    float statusTop = 0.0f;
    D2D1_RECT_F rcPreview = {};
    D2D1_RECT_F rcBtn[3] = {};
    D2D1_RECT_F rcSwitch = {};
    D2D1_RECT_F rcSwitchLabel = {};
    D2D1_RECT_F rcLang = {};
    std::vector<D2D1_RECT_F> rcChips;

    int hover = -1;
    int pressed = -1;
    HICON hIcon = nullptr;
};
