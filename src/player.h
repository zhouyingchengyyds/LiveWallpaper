#pragma once

#include "common.h"
#include "gfx.h"
#include "video.h"

enum class PlayerError { None, OpenFailed, DeviceCreateFailed, DecodeFailed, DeviceLost };

struct PlayerStatus {
    bool opened = false;
    bool hardware = false;
    bool wallpaperOn = false;
    bool paused = false;
    bool deviceLost = false;
    UINT srcW = 0;
    UINT srcH = 0;
    PlayerError error = PlayerError::None;
};

// 唯一使用 D3D11 / Media Foundation 的线程：解码 + 渲染 + 节拍都在这里
class Player {
public:
    using Callback = std::function<void()>;

    bool Start(HWND hwndMain);
    void Stop();

    void OpenFile(const std::wstring& path);
    void SetWallpaperTargets(std::vector<HWND> hwnds);
    void ClearWallpaperTargets();
    void ClearWallpaperTargetsSync();  // 等工作线程释放完交换链再返回
    void RenewGraphics();              // 渲染层整体重建（换视频时隔离新旧解码器）
    void SetPreviewTarget(HWND hwnd);
    void ClearPreviewTarget();
    void SetPaused(bool paused);

private:
    enum class Cmd { OpenFile, SetWallpaper, ClearWallpaper, SetPreview, ClearPreview, SetPaused, Shutdown, Callback };

    struct Command {
        Cmd type = Cmd::Callback;
        std::wstring arg;
        std::vector<HWND> hwnds;
        bool flag = false;
        Callback fn;
        HANDLE ack = nullptr;
    };

    void Post(Command&& cmd);
    void ThreadMain();
    void HandleCommands();
    void Execute(Command& cmd);
    void WaitUntil(LONGLONG targetQpc);
    void PostStatus();
    void ClearWallpaperInternal();
    bool ShouldRender() const;
    LONGLONG NowQpc() const;
    LONGLONG TsToQpc(LONGLONG ts) const;

    HWND hwndMain = nullptr;
    HANDLE hCmdEvent = nullptr;
    HANDLE hTimer = nullptr;
    std::mutex mtx;
    std::deque<Command> queue;
    std::thread th;
    bool shutdown = false;

    GfxDevice gfx;
    VideoSource src;
    std::vector<std::unique_ptr<SwapChainTarget>> wallpaperTargets;
    std::unique_ptr<SwapChainTarget> previewTarget;
    bool gfxOk = false;
    bool paused = false;
    LONGLONG qpcFreq = 0;
    LONGLONG clockBase = 0;
    int framesSinceSeek = 0;
    PlayerStatus status;
};
