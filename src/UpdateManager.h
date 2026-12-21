#pragma once
#include <string>
#include <windows.h>
#ifndef PC_CLEANER_VERSION
#define PC_CLEANER_VERSION "0.0.0"
#endif
std::string CheckForUpdatesJson();
bool DownloadAndInstallUpdate(const std::string& downloadUrl, const std::string& checksumUrl, HWND window);
