#pragma once
#include <string>
#include <windows.h>
inline constexpr char PC_CLEANER_VERSION[] = "1.0.0";
std::string CheckForUpdatesJson();
bool DownloadAndInstallUpdate(const std::string& downloadUrl, HWND window);
