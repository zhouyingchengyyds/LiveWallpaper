#pragma once

#include "common.h"

enum class Lang { Zh, En };

// 界面文案 ID；顺序与 i18n.cpp 中的文案表一一对应
enum class Str {
    AppTitle,
    PreviewHint,
    BtnChooseVideo,
    BtnApplyWallpaper,
    BtnStopWallpaper,
    AutostartLabel,
    TrayShow,
    TrayExit,
    FilterVideoFiles,
    FilterAllFiles,
    DialogTitle,
    SubtitleEmpty,
    StatusNoVideo,
    StatusHardware,
    StatusSoftware,
    StatusPaused,
    StatusWallpaperOn,
    StatusPreviewOnly,
    MonitorChipFmt,
    ErrorOpenFailed,
    ErrorDeviceCreateFailed,
    ErrorDecodeFailed,
    ErrorDeviceLost,
    LangSwitch,
    Count
};

// saved 为空时跟随系统显示语言，否则为 "zh" / "en"
void InitLanguage(const std::wstring& saved);
Lang GetLanguage();
void SetLanguage(Lang lang);
const wchar_t* CurrentLanguageTag();
const wchar_t* Tr(Str id);
