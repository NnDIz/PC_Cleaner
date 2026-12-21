#pragma once
#include <string>
#include <windows.h>
inline constexpr char PC_CLEANER_VERSION[] = "1.0.1";
std::string CheckForUpdatesJson();
bool DownloadAndInstallUpdate(const std::string& downloadUrl, const std::string& checksumUrl, HWND window);
