#include "i18n.h"

namespace {

// 顺序必须与 i18n.h 中的 Str 枚举一致
const wchar_t* const kText[][2] = {
    {L"动态壁纸", L"LiveWallpaper"},                                            // AppTitle
    {L"选择视频后在此预览实际效果", L"Choose a video to preview it here"},        // PreviewHint
    {L"选择视频", L"Choose Video"},                                             // BtnChooseVideo
    {L"应用为壁纸", L"Apply Wallpaper"},                                        // BtnApplyWallpaper
    {L"停止壁纸", L"Stop Wallpaper"},                                           // BtnStopWallpaper
    {L"开机自启", L"Start with Windows"},                                       // AutostartLabel
    {L"显示主界面", L"Show Window"},                                            // TrayShow
    {L"退出", L"Exit"},                                                         // TrayExit
    {L"视频文件", L"Video files"},                                              // FilterVideoFiles
    {L"所有文件", L"All files"},                                                // FilterAllFiles
    {L"选择壁纸视频", L"Choose a wallpaper video"},                              // DialogTitle
    {L"选择一个视频，预览后应用到桌面", L"Choose a video, preview it, then apply it to your desktop"},  // SubtitleEmpty
    {L"未选择视频", L"No video selected"},                                      // StatusNoVideo
    {L"硬件解码", L"Hardware decoding"},                                        // StatusHardware
    {L"软件解码", L"Software decoding"},                                        // StatusSoftware
    {L"已暂停（全屏程序运行中）", L"Paused (fullscreen app running)"},            // StatusPaused
    {L"壁纸运行中", L"Wallpaper running"},                                      // StatusWallpaperOn
    {L"仅预览", L"Preview only"},                                               // StatusPreviewOnly
    {L"显示器 %u · %d×%d", L"Display %u · %d×%d"},                              // MonitorChipFmt
    {L"无法打开该视频（格式或解码器不支持）", L"Cannot open this video (unsupported format or missing codec)"},  // ErrorOpenFailed
    {L"无法创建 Direct3D 设备", L"Failed to create the Direct3D device"},       // ErrorDeviceCreateFailed
    {L"视频解码失败", L"Video decoding failed"},                                // ErrorDecodeFailed
    {L"显卡设备丢失，请重新应用壁纸", L"GPU device lost, please apply the wallpaper again"},  // ErrorDeviceLost
    {L"English", L"中文"},                                                      // LangSwitch
};

static_assert(sizeof(kText) / sizeof(kText[0]) == (size_t)Str::Count, "kText out of sync with Str enum");

Lang g_lang = Lang::Zh;

}  // namespace

void InitLanguage(const std::wstring& saved)
{
    if (saved == L"zh") {
        g_lang = Lang::Zh;
    } else if (saved == L"en") {
        g_lang = Lang::En;
    } else {
        g_lang = (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE) ? Lang::Zh : Lang::En;
    }
}

Lang GetLanguage()
{
    return g_lang;
}

void SetLanguage(Lang lang)
{
    g_lang = lang;
}

const wchar_t* CurrentLanguageTag()
{
    return g_lang == Lang::En ? L"en" : L"zh";
}

const wchar_t* Tr(Str id)
{
    const size_t index = (size_t)id;
    if (index >= (size_t)Str::Count) return L"";
    return kText[index][g_lang == Lang::En ? 1 : 0];
}
