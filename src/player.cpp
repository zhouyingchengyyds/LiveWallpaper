#include "player.h"

bool Player::Start(HWND hwnd)
{
    hwndMain = hwnd;
    hCmdEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hCmdEvent) return false;
    th = std::thread(&Player::ThreadMain, this);
    return true;
}

void Player::Stop()
{
    if (!th.joinable()) return;
    Command cmd;
    cmd.type = Cmd::Shutdown;
    Post(std::move(cmd));
    th.join();
    if (hCmdEvent) {
        CloseHandle(hCmdEvent);
        hCmdEvent = nullptr;
    }
}

void Player::OpenFile(const std::wstring& path)
{
    Command cmd;
    cmd.type = Cmd::OpenFile;
    cmd.arg = path;
    Post(std::move(cmd));
}

void Player::SetWallpaperTargets(std::vector<HWND> hwnds)
{
    Command cmd;
    cmd.type = Cmd::SetWallpaper;
    cmd.hwnds = std::move(hwnds);
    Post(std::move(cmd));
}

void Player::ClearWallpaperTargets()
{
    Command cmd;
    cmd.type = Cmd::ClearWallpaper;
    Post(std::move(cmd));
}

void Player::ClearWallpaperTargetsSync()
{
    HANDLE ack = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ack) {
        ClearWallpaperTargets();
        return;
    }
    Command cmd;
    cmd.type = Cmd::Callback;
    cmd.ack = ack;
    cmd.fn = [this] { ClearWallpaperInternal(); };
    Post(std::move(cmd));
    WaitForSingleObject(ack, 3000);
    CloseHandle(ack);
}

void Player::RenewGraphics()
{
    HANDLE ack = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!ack) return;

    Command cmd;
    cmd.type = Cmd::Callback;
    cmd.ack = ack;
    cmd.fn = [this] {
        // 先把所有引用视频纹理的对象放掉
        ClearWallpaperInternal();
        if (previewTarget) {
            previewTarget->Destroy();
            previewTarget.reset();
        }
        src.Close();
        // 再整体重建设备：Media Foundation 会用内部线程异步销毁旧解码器，
        // 只有换掉设备才能保证它操作的旧设备与新解码器完全隔离
        gfx.Shutdown();
        gfxOk = gfx.Init();
        status.wallpaperOn = false;
        Log(L"[player] graphics renewed ok=%d", gfxOk ? 1 : 0);
    };

    Post(std::move(cmd));
    WaitForSingleObject(ack, 5000);
    CloseHandle(ack);
}

void Player::SetPreviewTarget(HWND hwnd)
{
    Command cmd;
    cmd.type = Cmd::SetPreview;
    cmd.hwnds.push_back(hwnd);
    Post(std::move(cmd));
}

void Player::ClearPreviewTarget()
{
    Command cmd;
    cmd.type = Cmd::ClearPreview;
    Post(std::move(cmd));
}

void Player::SetPaused(bool value)
{
    Command cmd;
    cmd.type = Cmd::SetPaused;
    cmd.flag = value;
    Post(std::move(cmd));
}

void Player::Post(Command&& cmd)
{
    {
        std::lock_guard<std::mutex> lock(mtx);
        queue.push_back(std::move(cmd));
    }
    SetEvent(hCmdEvent);
}

LONGLONG Player::NowQpc() const
{
    LARGE_INTEGER li;
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

LONGLONG Player::TsToQpc(LONGLONG ts) const
{
    return (ts * qpcFreq) / 10000000LL;
}

bool Player::ShouldRender() const
{
    return gfxOk && src.IsOpen() && !paused && (!wallpaperTargets.empty() || previewTarget != nullptr);
}

void Player::PostStatus()
{
    if (!hwndMain) return;
    PlayerStatus* copy = new PlayerStatus(status);
    if (!PostMessageW(hwndMain, WM_APP_PLAYER_STATUS, 0, (LPARAM)copy)) delete copy;
}

void Player::ClearWallpaperInternal()
{
    for (auto& t : wallpaperTargets) t->Destroy();
    wallpaperTargets.clear();
    // flip 模型的交换链是延迟销毁的：必须等 GPU 真正释放，才能在同一 HWND 上建新交换链
    if (gfxOk && gfx.ctx) gfx.ctx->Flush();
    status.wallpaperOn = false;
    PostStatus();
}

void Player::HandleCommands()
{
    for (;;) {
        // 先复位事件再取队列，保证「取了空队列」之后到达的命令一定能唤醒下一次等待
        ResetEvent(hCmdEvent);
        std::deque<Command> local;
        {
            std::lock_guard<std::mutex> lock(mtx);
            local.swap(queue);
        }
        if (local.empty()) break;
        for (Command& cmd : local) Execute(cmd);
    }
}

void Player::Execute(Command& cmd)
{
    switch (cmd.type) {
    case Cmd::OpenFile: {
        Log(L"[player] open begin");
        src.Close();
        clockBase = NowQpc();
        framesSinceSeek = 0;
        HRESULT hr = src.Open(gfx, cmd.arg);
        Log(L"[player] open end hr=0x%08X", (unsigned)hr);
        status.deviceLost = false;
        if (FAILED(hr)) {
            status.opened = false;
            status.hardware = false;
            status.srcW = 0;
            status.srcH = 0;
            status.error = PlayerError::OpenFailed;
        } else {
            status.opened = true;
            status.error = PlayerError::None;
            status.hardware = src.IsHardware();
            status.srcW = src.SrcWidth();
            status.srcH = src.SrcHeight();
        }
        PostStatus();
        break;
    }
    case Cmd::SetWallpaper: {
        ClearWallpaperInternal();
        for (HWND hwnd : cmd.hwnds) {
            auto target = std::make_unique<SwapChainTarget>();
            if (target->Create(gfx, hwnd)) wallpaperTargets.push_back(std::move(target));
            else Log(L"[player] swap chain create failed for hwnd=%p", hwnd);
        }
        status.wallpaperOn = !wallpaperTargets.empty();
        Log(L"[player] wallpaper targets: requested=%u created=%u", (unsigned)cmd.hwnds.size(),
            (unsigned)wallpaperTargets.size());
        PostStatus();
        break;
    }
    case Cmd::ClearWallpaper:
        ClearWallpaperInternal();
        PostStatus();
        break;
    case Cmd::SetPreview: {
        if (previewTarget) previewTarget->Destroy();
        previewTarget = std::make_unique<SwapChainTarget>();
        if (!previewTarget->Create(gfx, cmd.hwnds.empty() ? nullptr : cmd.hwnds[0])) previewTarget.reset();
        break;
    }
    case Cmd::ClearPreview:
        if (previewTarget) previewTarget->Destroy();
        previewTarget.reset();
        break;
    case Cmd::SetPaused:
        paused = cmd.flag;
        status.paused = paused;
        Log(L"[player] paused=%d", paused ? 1 : 0);
        PostStatus();
        break;
    case Cmd::Shutdown:
        shutdown = true;
        break;
    case Cmd::Callback:
        if (cmd.fn) cmd.fn();
        if (cmd.ack) SetEvent(cmd.ack);
        break;
    }
}

void Player::WaitUntil(LONGLONG targetQpc)
{
    for (;;) {
        LONGLONG now = NowQpc();
        if (now >= targetQpc) return;

        LARGE_INTEGER due;
        due.QuadPart = -((targetQpc - now) * 10000000LL / qpcFreq);
        if (due.QuadPart >= 0) return;
        if (!SetWaitableTimer(hTimer, &due, 0, nullptr, nullptr, FALSE)) return;

        HANDLE handles[2] = {hCmdEvent, hTimer};
        DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (wait == WAIT_OBJECT_0) {
            HandleCommands();
            if (shutdown || !ShouldRender()) return;
        } else {
            return;
        }
    }
}

void Player::ThreadMain()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Log(L"[player] worker thread id=%u", (unsigned)GetCurrentThreadId());

    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    qpcFreq = freq.QuadPart;

    hTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

    gfxOk = gfx.Init();
    if (!gfxOk) {
        status.error = PlayerError::DeviceCreateFailed;
        PostStatus();
    }

    while (true) {
        HandleCommands();
        if (shutdown) break;

        if (!ShouldRender()) {
            WaitForSingleObject(hCmdEvent, INFINITE);
            continue;
        }

        VideoFrame frame;
        HRESULT hr = src.ReadNext(frame, gfx);
        if (hr == MF_E_END_OF_STREAM) {
            if (framesSinceSeek == 0) {
                // seek 无效（不可定位的源）：重新打开
                std::wstring path = src.Path();
                src.Close();
                src.Open(gfx, path);
            } else {
                src.SeekToStart();
            }
            framesSinceSeek = 0;
            continue;
        }
        if (hr == S_FALSE) continue;
        if (FAILED(hr)) {
            Log(L"[player] ReadNext failed hr=0x%08X", (unsigned)hr);
            src.Close();
            status.opened = false;
            status.error = PlayerError::DecodeFailed;
            PostStatus();
            continue;
        }
        framesSinceSeek++;

        if (status.hardware != src.IsHardware() || status.srcW != src.SrcWidth() ||
            status.srcH != src.SrcHeight()) {
            status.hardware = src.IsHardware();
            status.srcW = src.SrcWidth();
            status.srcH = src.SrcHeight();
            PostStatus();
        }

        // 帧率由视频自身时间戳决定：到点才呈现，没有新帧就不 Present
        LONGLONG now = NowQpc();
        LONGLONG target = clockBase + TsToQpc(frame.ts);
        if (now - target > qpcFreq / 10) {  // 落后超过 100ms：重定时间基准，避免追帧
            clockBase = now - TsToQpc(frame.ts);
            target = now;
        }
        if (target > now) WaitUntil(target);
        if (shutdown) break;

        FrameView view;
        view.srv = frame.srv;

        bool allOccluded = true;
        int targetCount = 0;
        bool deviceLost = false;

        for (auto& t : wallpaperTargets) {
            targetCount++;
            if (!t->occluded) {
                ShaderParams p = MakeParams(src.SrcWidth(), src.SrcHeight(), src.ParN(), src.ParD(), src.Rotation(),
                                            t->Width(), t->Height());
                t->Draw(gfx, view, p);
            }
            HRESULT pr = t->Present();
            if (pr == DXGI_STATUS_OCCLUDED) {
                t->occluded = true;
            } else {
                t->occluded = false;
                allOccluded = false;
                if (FAILED(pr)) deviceLost = true;
            }
        }

        if (previewTarget) {
            targetCount++;
            ShaderParams p = MakeParams(src.SrcWidth(), src.SrcHeight(), src.ParN(), src.ParD(), src.Rotation(),
                                        previewTarget->Width(), previewTarget->Height());
            previewTarget->Draw(gfx, view, p);
            HRESULT pr = previewTarget->Present();
            if (pr == DXGI_STATUS_OCCLUDED) {
                previewTarget->occluded = true;
            } else {
                previewTarget->occluded = false;
                allOccluded = false;
                if (FAILED(pr)) deviceLost = true;
            }
        }

        frame.Reset();  // Present 返回之后再释放采样

        if (deviceLost) {
            Log(L"[player] device lost");
            ClearWallpaperInternal();
            if (previewTarget) previewTarget->Destroy();
            previewTarget.reset();
            src.Close();
            status.opened = false;
            status.deviceLost = true;
            status.error = PlayerError::DeviceLost;
            PostStatus();
            continue;
        }

        // 全部目标都被遮挡（桌面被完全盖住）：降低解码频率
        if (targetCount > 0 && allOccluded) Sleep(200);
    }

    if (previewTarget) previewTarget->Destroy();
    previewTarget.reset();
    ClearWallpaperInternal();
    src.Close();
    gfx.Shutdown();
    if (hTimer) {
        CloseHandle(hTimer);
        hTimer = nullptr;
    }
    CoUninitialize();
}
