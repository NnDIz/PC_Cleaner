#pragma once

#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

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
