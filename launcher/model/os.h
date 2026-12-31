// What the launcher calls things on each system, in one place.
#pragma once

namespace launcher::os
{
#ifdef _WIN32
    constexpr bool kWindows = true;
    constexpr const char *kLauncherExe = "LCSLauncher.exe";
    constexpr const char *kShortcutName = "GTA Liberty City Stories.lnk";
    constexpr const char *kGameExe = "lcs.exe";
    constexpr const char *kGame = "play\\lcs.exe"; // the installed game, as the player sees it in messages
    constexpr const char *kBuildIni = "build\\lcs.ini";
#else
    constexpr bool kWindows = false;
    constexpr const char *kLauncherExe = "LCSLauncher";
    constexpr const char *kShortcutName = "gta-lcs-launcher.desktop";
    constexpr const char *kGameExe = "lcs";
    constexpr const char *kGame = "play/lcs"; // the installed game, as the player sees it in messages
    constexpr const char *kBuildIni = "build/lcs.ini";
#endif
}
