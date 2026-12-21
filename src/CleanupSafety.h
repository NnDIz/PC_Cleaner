#pragma once

#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdint>

namespace CleanupSafety
{
    namespace fs = std::filesystem;

    inline bool SamePathComponent(const fs::path& left, const fs::path& right)
    {
        const std::wstring a = left.native();
        const std::wstring b = right.native();
        return CompareStringOrdinal(
            a.c_str(), static_cast<int>(a.size()),
            b.c_str(), static_cast<int>(b.size()),
            TRUE
        ) == CSTR_EQUAL;
    }

    inline bool SamePath(const fs::path& left, const fs::path& right)
    {
        if (left.empty() || right.empty())
            return false;

        const fs::path normalizedLeft = left.lexically_normal();
        const fs::path normalizedRight = right.lexically_normal();
        auto leftIt = normalizedLeft.begin();
        auto rightIt = normalizedRight.begin();

        for (; leftIt != normalizedLeft.end() && rightIt != normalizedRight.end(); ++leftIt, ++rightIt)
        {
            if (!SamePathComponent(*leftIt, *rightIt))
                return false;
        }
        return leftIt == normalizedLeft.end() && rightIt == normalizedRight.end();
    }

    inline bool IsDedicatedTempDirectory(const fs::path& path)
    {
        if (path.empty() || !path.is_absolute())
            return false;

        fs::path normalized = path.lexically_normal();
        if (normalized.filename().empty())
            normalized = normalized.parent_path();

        const fs::path name = normalized.filename();
        return SamePathComponent(name, fs::path(L"Temp")) ||
               SamePathComponent(name, fs::path(L"Tmp"));
    }

    // Accept only an existing, ordinary file. Reparse points are never deletion targets.
    inline bool IsRegularNonReparseFile(const fs::path& file)
    {
        if (file.empty())
            return false;

        const DWORD attributes = GetFileAttributesW(file.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            return false;

        std::error_code ec;
        return fs::is_regular_file(file, ec) && !ec;
    }

    // Delete through the already-open file handle. The final path is compared with the
    // path approved by the caller, so a path swapped between validation and open is rejected.
    // FILE_FLAG_OPEN_REPARSE_POINT ensures the leaf itself is not followed.
    inline bool DeleteRegularFileIfUnchanged(
        const fs::path& file,
        const fs::path& expectedCanonicalPath,
        std::uintmax_t& deletedSize)
    {
        deletedSize = 0;
        if (file.empty() || expectedCanonicalPath.empty())
            return false;

        HANDLE handle = CreateFileW(
            file.c_str(),
            DELETE | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr
        );
        if (handle == INVALID_HANDLE_VALUE)
            return false;

        struct HandleGuard
        {
            HANDLE value;
            ~HandleGuard() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
        } guard{ handle };

        FILE_ATTRIBUTE_TAG_INFO attributes{};
        if (!GetFileInformationByHandleEx(
                handle, FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
            (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
            return false;

        const DWORD required = GetFinalPathNameByHandleW(
            handle, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (required == 0 || required > 32760)
            return false;

        std::vector<wchar_t> finalPathBuffer(static_cast<size_t>(required) + 1);
        const DWORD written = GetFinalPathNameByHandleW(
            handle, finalPathBuffer.data(),
            static_cast<DWORD>(finalPathBuffer.size()),
            FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (written == 0 || written >= finalPathBuffer.size())
            return false;

        std::wstring finalPath(finalPathBuffer.data(), written);
        if (finalPath.rfind(L"\\\\?\\UNC\\", 0) == 0)
            finalPath = L"\\\\" + finalPath.substr(8);
        else if (finalPath.rfind(L"\\\\?\\", 0) == 0)
            finalPath.erase(0, 4);

        fs::path expected = expectedCanonicalPath;
        std::wstring expectedText = expected.native();
        if (expectedText.rfind(L"\\\\?\\UNC\\", 0) == 0)
        {
            expectedText = L"\\\\" + expectedText.substr(8);
            expected = fs::path(expectedText);
        }
        else if (expectedText.rfind(L"\\\\?\\", 0) == 0)
        {
            expected = fs::path(expectedText.substr(4));
        }

        if (!SamePath(fs::path(finalPath), expected))
            return false;

        LARGE_INTEGER size{};
        if (!GetFileSizeEx(handle, &size) || size.QuadPart < 0)
            return false;

        FILE_DISPOSITION_INFO disposition{};
        disposition.DeleteFile = TRUE;
        if (!SetFileInformationByHandle(
                handle, FileDispositionInfo, &disposition, sizeof(disposition)))
            return false;

        deletedSize = static_cast<std::uintmax_t>(size.QuadPart);
        return true;
    }

    // The target must be a strict descendant of the approved root.
    inline bool IsPathInside(const fs::path& candidate, const fs::path& root)
    {
        if (candidate.empty() || root.empty() ||
            !candidate.is_absolute() || !root.is_absolute())
            return false;

        const fs::path normalizedCandidate = candidate.lexically_normal();
        const fs::path normalizedRoot = root.lexically_normal();

        auto candidateIt = normalizedCandidate.begin();
        auto rootIt = normalizedRoot.begin();
        for (; rootIt != normalizedRoot.end(); ++rootIt, ++candidateIt)
        {
            if (candidateIt == normalizedCandidate.end() ||
                !SamePathComponent(*candidateIt, *rootIt))
                return false;
        }
        return candidateIt != normalizedCandidate.end();
    }

    // Opera stores these disposable cache folders directly under its install profile.
    inline bool HasApprovedDirectCacheDirectory(
        const fs::path& candidate,
        const fs::path& root,
        const std::vector<std::wstring>& allowedNames)
    {
        if (!IsPathInside(candidate, root))
            return false;

        const fs::path relative = candidate.lexically_normal().lexically_relative(root.lexically_normal());
        auto it = relative.begin();
        if (it == relative.end())
            return false;

        bool approved = false;
        for (const auto& allowedName : allowedNames)
        {
            if (SamePathComponent(*it, fs::path(allowedName)))
            {
                approved = true;
                break;
            }
        }
        if (!approved)
            return false;

        ++it;
        return it != relative.end();
    }

    // Browser cache files must be exactly under <profile>/<approved-cache-dir>/.
    // This prevents an unrelated nested directory named "Cache" from being trusted.
    inline bool HasApprovedCacheDirectory(
        const fs::path& candidate,
        const fs::path& root,
        const std::vector<std::wstring>& allowedNames)
    {
        if (!IsPathInside(candidate, root))
            return false;

        const fs::path relative = candidate.lexically_normal().lexically_relative(root.lexically_normal());
        auto it = relative.begin();
        if (it == relative.end())
            return false; // profile directory
        ++it; // approved cache directory
        if (it == relative.end())
            return false;

        bool approved = false;
        for (const auto& allowedName : allowedNames)
        {
            if (SamePathComponent(*it, fs::path(allowedName)))
            {
                approved = true;
                break;
            }
        }
        if (!approved)
            return false;

        ++it; // at least one file component must follow the cache directory
        return it != relative.end();
    }
}
