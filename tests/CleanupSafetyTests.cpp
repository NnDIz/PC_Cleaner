#include "CleanupSafety.h"

#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

int main()
{
    int failures = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << (condition ? "[PASS] " : "[FAIL] ") << name << '\n';
        if (!condition) ++failures;
    };

    const fs::path temp(L"C:\\Users\\Tester\\AppData\\Local\\Temp");
    const fs::path tmp(L"C:\\Users\\Tester\\AppData\\Local\\Tmp");
    check(CleanupSafety::IsDedicatedTempDirectory(temp), "dedicated Temp directory accepted");
    check(CleanupSafety::IsDedicatedTempDirectory(tmp), "dedicated Tmp directory accepted");
    check(CleanupSafety::IsDedicatedTempDirectory(fs::path(L"c:\\users\\tester\\TEMP")), "Temp matching is case-insensitive");
    check(!CleanupSafety::IsDedicatedTempDirectory(temp / L"nested"), "nested folder is not a Temp root");
    check(!CleanupSafety::IsDedicatedTempDirectory(fs::path(L"C:\\")), "drive root is rejected");
    check(!CleanupSafety::IsDedicatedTempDirectory(fs::path(L"Temp")), "relative Temp path is rejected");

    const fs::path root(L"C:\\Users\\Tester\\AppData\\Local\\Google\\Chrome\\User Data");
    const fs::path safeFile = root / L"Default" / L"Cache" / L"data_0";
    check(CleanupSafety::IsPathInside(safeFile, root), "file below approved root accepted");
    check(!CleanupSafety::IsPathInside(root, root), "approved root itself is not a deletable file");
    check(!CleanupSafety::IsPathInside(fs::path(L"C:\\Users\\Tester\\AppData\\Local\\Google\\Chrome\\User DataBackup\\Default\\Cache\\data"), root), "sibling prefix attack rejected");
    check(!CleanupSafety::IsPathInside(root / L"..\\..\\Documents\\private.txt", root), "path traversal outside root rejected");

    const std::vector<std::wstring> chromiumCaches = { L"Cache", L"Code Cache", L"GPUCache" };
    check(CleanupSafety::HasApprovedCacheDirectory(safeFile, root, chromiumCaches), "Chrome profile cache file accepted");
    check(CleanupSafety::HasApprovedCacheDirectory(root / L"Profile 1" / L"GPUCache" / L"subdir" / L"data", root, chromiumCaches), "nested file inside approved cache accepted");
    check(!CleanupSafety::HasApprovedCacheDirectory(root / L"Default" / L"Extensions" / L"Cache" / L"payload", root, chromiumCaches), "unrelated nested Cache folder rejected");
    check(!CleanupSafety::HasApprovedCacheDirectory(root / L"Default" / L"History", root, chromiumCaches), "browser history rejected");
    check(!CleanupSafety::HasApprovedCacheDirectory(root / L"Default" / L"Cache", root, chromiumCaches), "cache directory itself is not a file");

    const fs::path firefoxRoot(L"C:\\Users\\Tester\\AppData\\Local\\Mozilla\\Firefox\\Profiles");
    check(CleanupSafety::HasApprovedCacheDirectory(firefoxRoot / L"abc.default-release" / L"cache2" / L"entries" / L"index", firefoxRoot, { L"cache2" }), "Firefox cache2 file accepted");

    std::cout << "\nFailures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
