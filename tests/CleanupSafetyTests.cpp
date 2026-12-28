#include "CleanupSafety.h"

#include <iostream>
#include <windows.h>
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

    check(CleanupSafety::IsProtectedSystemPath(fs::path(L"C:\\Windows\\System32")), "Windows system directory is protected");
    check(CleanupSafety::IsProtectedSystemPath(fs::path(L"C:\\Program Files\\Example")), "Program Files is protected");
    check(CleanupSafety::IsProtectedSystemPath(fs::path(L"C:\\Users\\Tester\\AppData\\Roaming\\AppData")), "application data path is protected");
    check(!CleanupSafety::IsProtectedSystemPath(fs::path(L"C:\\Users\\Tester\\Documents")), "ordinary Documents folder is not classified as a system folder");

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

    const fs::path operaRoot(L"C:\\Users\\Tester\\AppData\\Roaming\\Opera Software\\Opera Stable");
    check(CleanupSafety::HasApprovedDirectCacheDirectory(operaRoot / L"Cache" / L"data", operaRoot, chromiumCaches), "Opera direct cache file accepted");
    check(CleanupSafety::HasApprovedDirectCacheDirectory(operaRoot / L"GPUCache" / L"data", operaRoot, chromiumCaches), "Opera direct GPU cache file accepted");
    check(!CleanupSafety::HasApprovedDirectCacheDirectory(operaRoot / L"Extensions" / L"Cache" / L"data", operaRoot, chromiumCaches), "nested unrelated Opera Cache folder rejected");

    const fs::path firefoxRoot(L"C:\\Users\\Tester\\AppData\\Local\\Mozilla\\Firefox\\Profiles");
    check(CleanupSafety::HasApprovedCacheDirectory(firefoxRoot / L"abc.default-release" / L"cache2" / L"entries" / L"index", firefoxRoot, { L"cache2" }), "Firefox cache2 file accepted");


    // Exercise file attributes against the real Windows filesystem, not just path strings.
    wchar_t tempBase[MAX_PATH]{};
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempBase);
    check(tempLength > 0 && tempLength < MAX_PATH, "Windows temporary directory is available");
    if (tempLength > 0 && tempLength < MAX_PATH)
    {
        wchar_t uniquePath[MAX_PATH]{};
        check(GetTempFileNameW(tempBase, L"PCC", 0, uniquePath) != 0, "temporary test path created");
        const fs::path testRoot(uniquePath);
        DeleteFileW(uniquePath);
        check(CreateDirectoryW(testRoot.c_str(), nullptr) != 0, "temporary test directory created");

        const fs::path ordinaryFile = testRoot / L"ordinary.tmp";
        HANDLE fileHandle = CreateFileW(ordinaryFile.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        const bool fileCreated = fileHandle != INVALID_HANDLE_VALUE;
        if (fileCreated) CloseHandle(fileHandle);
        check(fileCreated, "ordinary test file created");
        check(CleanupSafety::IsRegularNonReparseFile(ordinaryFile), "ordinary file accepted");
        check(!CleanupSafety::IsRegularNonReparseFile(testRoot), "directory rejected as a deletion target");
        check(!CleanupSafety::IsRegularNonReparseFile(testRoot / L"missing.tmp"), "missing file rejected");

        const fs::path linkFile = testRoot / L"linked.tmp";
        if (CreateSymbolicLinkW(linkFile.c_str(), ordinaryFile.c_str(), 0x2) ||
            CreateSymbolicLinkW(linkFile.c_str(), ordinaryFile.c_str(), 0))
        {
            check(!CleanupSafety::IsRegularNonReparseFile(linkFile), "file symbolic link rejected");
            std::error_code canonicalEc;
            const fs::path canonicalTarget = fs::canonical(ordinaryFile, canonicalEc);
            std::uintmax_t deletedSize = 0;
            check(!canonicalEc && !CleanupSafety::DeleteRegularFileIfUnchanged(
                linkFile, canonicalTarget, deletedSize), "handle-based deletion rejects symbolic links");
            check(fs::exists(linkFile), "rejected symbolic link remains untouched");
            DeleteFileW(linkFile.c_str());
        }
        else
        {
            std::cout << "[SKIP] symbolic-link test unavailable (Windows privilege/policy)\n";
        }

        const fs::path lockedFile = testRoot / L"locked.tmp";
        HANDLE createLockedHandle = CreateFileW(lockedFile.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        const bool lockedCreated = createLockedHandle != INVALID_HANDLE_VALUE;
        check(lockedCreated, "locked-file test target created");
        if (lockedCreated)
        {
            CloseHandle(createLockedHandle);
            std::error_code lockedEc;
            const fs::path canonicalLocked = fs::canonical(lockedFile, lockedEc);
            HANDLE lockHandle = CreateFileW(lockedFile.c_str(), GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL, nullptr);
            check(lockHandle != INVALID_HANDLE_VALUE, "test file opened without delete sharing");
            std::uintmax_t deletedSize = 0;
            if (lockHandle != INVALID_HANDLE_VALUE)
            {
                check(!lockedEc && !CleanupSafety::DeleteRegularFileIfUnchanged(
                    lockedFile, canonicalLocked, deletedSize), "file held without delete sharing is skipped");
                CloseHandle(lockHandle);
                check(CleanupSafety::DeleteRegularFileIfUnchanged(
                    lockedFile, canonicalLocked, deletedSize), "file can be deleted after lock is released");
                check(!fs::exists(lockedFile), "handle-deleted file is absent");
            }
            else
            {
                DeleteFileW(lockedFile.c_str());
            }
        }

        DeleteFileW(ordinaryFile.c_str());
        RemoveDirectoryW(testRoot.c_str());
    }

    std::cout << "\nFailures: " << failures << '\n';
    return failures == 0 ? 0 : 1;
}
