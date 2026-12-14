#pragma once

#include "common.h"

struct AppSettings {
    std::wstring videoPath;
    bool autostart = false;
    std::wstring language;  // "" 跟随系统，或 "zh" / "en"
};

AppSettings LoadSettings();
void SaveSettings(const AppSettings& s);

bool GetAutostart();
void SetAutostart(bool on);
