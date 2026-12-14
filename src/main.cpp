#include "common.h"
#include "ui.h"

#include <dbghelp.h>

namespace {

// 崩溃时记录异常地址与所属模块，便于定位（仅诊断用途）
LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info)
{
    if (!info || !info->ExceptionRecord) return EXCEPTION_EXECUTE_HANDLER;

    void* address = info->ExceptionRecord->ExceptionAddress;
    Log(L"[crash] code=0x%08X address=%p thread=%u", (unsigned)info->ExceptionRecord->ExceptionCode, address,
        (unsigned)GetCurrentThreadId());

    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)address, &module) &&
        module) {
        wchar_t name[MAX_PATH] = {};
        GetModuleFileNameW(module, name, MAX_PATH);
        Log(L"[crash] module=%s offset=0x%llX", name,
            (unsigned long long)((BYTE*)address - (BYTE*)module));
    }

    wchar_t dumpPath[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, dumpPath) > 0) {
        wcscat_s(dumpPath, L"LiveWallpaper.dmp");
        HANDLE file = CreateFileW(dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION mei = {};
            mei.ThreadId = GetCurrentThreadId();
            mei.ExceptionPointers = info;
            mei.ClientPointers = FALSE;
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal, &mei, nullptr,
                              nullptr);
            CloseHandle(file);
            Log(L"[crash] dump written");
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    SetUnhandledExceptionFilter(&CrashFilter);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    bool autostart = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--autostart") == 0) autostart = true;
        }
        LocalFree(argv);
    }

    // 单实例：已有实例时把它的窗口唤到前台（开机自启时不打扰）
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\LiveWallpaperSingleton");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kMainClass, nullptr);
        if (existing && !autostart) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        CloseHandle(mutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HRESULT mfHr = MFStartup(MF_VERSION, 0);
    Log(L"[main] MFStartup hr=0x%08X", (unsigned)mfHr);

    MainWindow window;
    if (window.Create(hInst, autostart)) {
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    MFShutdown();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
