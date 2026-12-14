#include "settings.h"

namespace {

constexpr const wchar_t* kSettingsKey = L"Software\\LiveWallpaper\\Settings";
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kRunValue = L"LiveWallpaper";

std::wstring ReadString(HKEY h, const wchar_t* name)
{
    DWORD type = 0;
    DWORD cb = 0;
    if (RegQueryValueExW(h, name, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS) return {};
    if (type != REG_SZ || cb == 0) return {};

    std::wstring buf(cb / sizeof(wchar_t) + 1, L'\0');
    DWORD cbRead = (DWORD)(buf.size() * sizeof(wchar_t));
    if (RegQueryValueExW(h, name, nullptr, &type, (LPBYTE)buf.data(), &cbRead) != ERROR_SUCCESS) return {};
    buf.resize(wcslen(buf.c_str()));
    return buf;
}

void WriteString(HKEY h, const wchar_t* name, const std::wstring& value)
{
    RegSetValueExW(h, name, 0, REG_SZ, (const BYTE*)value.c_str(),
                   (DWORD)((value.size() + 1) * sizeof(wchar_t)));
}

}  // namespace

AppSettings LoadSettings()
{
    AppSettings s;
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_READ, &h) == ERROR_SUCCESS) {
        s.videoPath = ReadString(h, L"VideoPath");
        s.language = ReadString(h, L"Language");
        RegCloseKey(h);
    }
    // 以 Run 项的实际状态为准
    s.autostart = GetAutostart();
    return s;
}

void SaveSettings(const AppSettings& s)
{
    HKEY h = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_WRITE, nullptr, &h, nullptr) != ERROR_SUCCESS)
        return;
    WriteString(h, L"VideoPath", s.videoPath);
    WriteString(h, L"Language", s.language);
    DWORD v = s.autostart ? 1 : 0;
    RegSetValueExW(h, L"Autostart", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(h);
}

bool GetAutostart()
{
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &h) != ERROR_SUCCESS) return false;
    std::wstring v = ReadString(h, kRunValue);
    RegCloseKey(h);
    return !v.empty();
}

void SetAutostart(bool on)
{
    HKEY h = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_WRITE, nullptr, &h, nullptr) != ERROR_SUCCESS)
        return;
    if (on) {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = L"\"";
        cmd += exe;
        cmd += L"\" --autostart";
        WriteString(h, kRunValue, cmd);
    } else {
        RegDeleteValueW(h, kRunValue);
    }
    RegCloseKey(h);
}
