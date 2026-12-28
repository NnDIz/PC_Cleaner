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

    // Known Windows and application-data locations are readable for analysis,
    // but must never become generic cleanup/deletion targets.
    inline std::wstring ProtectedSystemFolderPurpose(const fs::path& path)
    {
        if (path.empty() || !path.is_absolute())
            return {};

        fs::path normalized = path.lexically_normal();
        std::vector<fs::path> parts;
        for (const auto& part : normalized.relative_path())
            parts.push_back(part);
        if (parts.empty())
            return {};

        const auto is = [](const fs::path& value, const wchar_t* name)
        {
            return SamePathComponent(value, fs::path(name));
        };

        const fs::path& top = parts.front();
        if (is(top, L"Windows"))
            return L"Папка Windows: системные компоненты, службы, драйверы и библиотеки операционной системы. Удаление может нарушить запуск Windows.";
        if (is(top, L"Program Files") || is(top, L"Program Files (x86)"))
            return L"Установленные программы и их компоненты. Удаление файлов вручную может повредить приложения и деинсталляторы.";
        if (is(top, L"ProgramData"))
            return L"Общие данные и настройки установленных программ и служб Windows. Не удаляйте содержимое вручную.";
        if (is(top, L"System Volume Information"))
            return L"Служебные данные тома: точки восстановления, индексирование и системные метаданные.";
        if (is(top, L"$Recycle.Bin"))
            return L"Системная корзина Windows. Её содержимое может включать файлы, которые пользователь ещё может восстановить.";
        if (is(top, L"Recovery"))
            return L"Средства восстановления Windows. Удаление может лишить компьютер возможности восстановиться.";
        if (is(top, L"Boot"))
            return L"Файлы загрузки Windows. Их изменение может сделать систему незагружаемой.";
        if (is(top, L"PerfLogs"))
            return L"Системные журналы производительности Windows.";
        if (is(top, L"MSOCache"))
            return L"Кэш установщика Microsoft Office, используемый для обслуживания и восстановления Office.";

        for (const auto& part : parts)
        {
            if (is(part, L"AppData"))
                return L"Данные и настройки приложений пользователя. Здесь могут храниться профили, базы данных, проекты и важные пользовательские параметры.";
            if (is(part, L"WinSxS"))
                return L"Хранилище компонентов Windows. Используется для обновления, восстановления и обслуживания системы.";
            if (is(part, L"System32") || is(part, L"SysWOW64"))
                return L"Системные исполняемые файлы, библиотеки и службы Windows.";
            if (is(part, L"DriverStore"))
                return L"Хранилище драйверов устройств Windows.";
            if (is(part, L"Installer"))
                return L"Кэш установщиков Windows Installer, необходимый для изменения, обновления и удаления программ.";
            if (is(part, L"servicing"))
                return L"Компоненты обслуживания и обновления Windows.";
        }
        return {};
    }

    inline bool IsProtectedSystemPath(const fs::path& path)
    {
        return !ProtectedSystemFolderPurpose(path).empty();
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
