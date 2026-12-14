#pragma once

#include "common.h"

struct AppSettings {
    std::wstring videoPath;
    bool autostart = false;
};

AppSettings LoadSettings();
void SaveSettings(const AppSettings& s);

bool GetAutostart();
void SetAutostart(bool on);
