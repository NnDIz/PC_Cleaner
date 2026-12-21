#include "Cleaner.h"

#include <windows.h>
#include <shlobj.h>

#include <system_error>
#include <algorithm>
#include <array>

namespace fs = std::filesystem;

namespace
{
    std::uintmax_t GetFileSize(
        const fs::path& path)
    {
        std::error_code ec;

        const auto size =
            fs::file_size(path, ec);

        if (ec)
            return 0;

        return size;
    }

    bool IsCacheDirectory(
        const std::wstring& name)
    {
        return
            name == L"Cache" ||
            name == L"Code Cache" ||
            name == L"GPUCache";
    }

    bool IsSelected(
        const std::vector<CleanCategory>& categories,
        CleanCategory category)
    {
        return std::find(
            categories.begin(),
            categories.end(),
            category
        ) != categories.end();
    }

    fs::path GetEnvironmentPath(const wchar_t* name)
    {
        const wchar_t* value = _wgetenv(name);
        return (value && *value) ? fs::path(value) : fs::path{};
    }

    bool SamePathComponent(const fs::path& left, const fs::path& right)
    {
        const std::wstring a = left.native();
        const std::wstring b = right.native();

        return CompareStringOrdinal(
            a.c_str(), static_cast<int>(a.size()),
            b.c_str(), static_cast<int>(b.size()),
            TRUE
        ) == CSTR_EQUAL;
    }

    bool IsDedicatedTempDirectory(const fs::path& path)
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

    bool IsPathInside(const fs::path& candidate, const fs::path& root)
    {
        auto candidateIt = candidate.begin();
        auto rootIt = root.begin();

        for (; rootIt != root.end(); ++rootIt, ++candidateIt)
        {
            if (candidateIt == candidate.end() ||
                !SamePathComponent(*candidateIt, *rootIt))
                return false;
        }

        // A cleanup target must be a child of the approved root, not the root itself.
        return candidateIt != candidate.end();
    }

    bool HasApprovedCacheDirectory(
        const fs::path& candidate,
        const fs::path& root,
        const std::vector<std::wstring>& allowedNames)
    {
        auto candidateIt = candidate.begin();
        auto rootIt = root.begin();

        for (; rootIt != root.end(); ++rootIt, ++candidateIt)
        {
            if (candidateIt == candidate.end() ||
                !SamePathComponent(*candidateIt, *rootIt))
                return false;
        }

        for (; candidateIt != candidate.end(); ++candidateIt)
        {
            for (const auto& allowedName : allowedNames)
            {
                if (SamePathComponent(*candidateIt, fs::path(allowedName)))
                    return true;
            }
        }

        return false;
    }

    bool IsApprovedCleanupFile(
        const fs::path& file,
        CleanCategory category)
    {
        if (file.empty())
            return false;

        const DWORD attributes = GetFileAttributesW(file.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            return false;

        fs::path allowedRoot;
        std::vector<std::wstring> requiredCacheNames;

        const fs::path local = GetEnvironmentPath(L"LOCALAPPDATA");
        const fs::path roaming = GetEnvironmentPath(L"APPDATA");

        switch (category)
        {
        case CleanCategory::UserTemp:
            allowedRoot = GetEnvironmentPath(L"TEMP");
            if (!IsDedicatedTempDirectory(allowedRoot))
                return false;
            break;

        case CleanCategory::WindowsTemp:
            allowedRoot = GetEnvironmentPath(L"WINDIR") / L"Temp";
            break;

        case CleanCategory::Chrome:
            allowedRoot = local / L"Google/Chrome/User Data";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::Edge:
            allowedRoot = local / L"Microsoft/Edge/User Data";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::Firefox:
            allowedRoot = local / L"Mozilla/Firefox/Profiles";
            requiredCacheNames = { L"cache2" };
            break;

        case CleanCategory::Opera:
            allowedRoot = roaming / L"Opera Software/Opera Stable";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::OperaGX:
            allowedRoot = roaming / L"Opera Software/Opera GX Stable";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::Brave:
            allowedRoot = local / L"BraveSoftware/Brave-Browser/User Data";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::Vivaldi:
            allowedRoot = local / L"Vivaldi/User Data";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::Yandex:
            allowedRoot = local / L"Yandex/YandexBrowser/User Data";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::Arc:
            allowedRoot = local / L"Arc/User Data";
            requiredCacheNames = { L"Cache", L"Code Cache", L"GPUCache" };
            break;

        case CleanCategory::RecycleBin:
        default:
            return false;
        }

        if (allowedRoot.empty() || !allowedRoot.is_absolute())
            return false;

        const DWORD rootAttributes = GetFileAttributesW(allowedRoot.c_str());
        if (rootAttributes == INVALID_FILE_ATTRIBUTES ||
            (rootAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
            (rootAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            return false;

        std::error_code ec;
        const fs::path canonicalRoot = fs::canonical(allowedRoot, ec);
        if (ec)
            return false;

        ec.clear();
        const fs::path canonicalFile = fs::canonical(file, ec);
        if (ec || !IsPathInside(canonicalFile, canonicalRoot))
            return false;

        if (!requiredCacheNames.empty() &&
            !HasApprovedCacheDirectory(canonicalFile, canonicalRoot, requiredCacheNames))
            return false;

        ec.clear();
        return fs::is_regular_file(canonicalFile, ec) && !ec;
    }

    std::uint64_t CountFiles(
        const fs::path& folder,
        const std::function<bool()>& isCancelled)
    {
        std::error_code ec;

        if (!fs::exists(folder, ec) || ec)
            return 0;

        std::uint64_t count = 0;

        fs::recursive_directory_iterator iterator(
            folder,
            fs::directory_options::skip_permission_denied,
            ec
        );

        fs::recursive_directory_iterator end;

        while (iterator != end)
        {
            if (isCancelled && isCancelled())
                return count;

            if (ec)
            {
                ec.clear();
                iterator.increment(ec);
                continue;
            }

            const auto& entry = *iterator;

            std::error_code typeEc;

            if (entry.is_symlink(typeEc))
            {
                iterator.disable_recursion_pending();
            }
            else if (
                entry.is_regular_file(typeEc) &&
                !typeEc)
            {
                count++;
            }

            iterator.increment(ec);
        }

        return count;
    }
}


// ============================================================
// SCAN FOLDER
// ============================================================

CategoryResult Cleaner::ScanFolder(
    CleanCategory category,
    const std::wstring& name,
    const fs::path& folder,
    const ScanProgressCallback& progress,
    int progressStart,
    int progressEnd)
{
    CategoryResult result;

    result.category = category;
    result.name = name;

    std::error_code ec;

    if (!fs::exists(folder, ec) || ec)
    {
        if (progress)
        {
            progress(
                progressEnd,
                category,
                name
            );
        }

        return result;
    }

    const std::uint64_t totalFiles =
        CountFiles(
            folder,
            [this]()
            {
                return IsScanCancelled();
            }
        );

    std::uint64_t processedFiles = 0;

    fs::recursive_directory_iterator iterator(
        folder,
        fs::directory_options::skip_permission_denied,
        ec
    );

    fs::recursive_directory_iterator end;

    while (iterator != end)
    {
        if (IsScanCancelled())
            return result;

        if (ec)
        {
            ec.clear();
            iterator.increment(ec);
            continue;
        }

        const auto& entry = *iterator;

        std::error_code typeEc;

        if (entry.is_symlink(typeEc))
        {
            iterator.disable_recursion_pending();

            iterator.increment(ec);
            continue;
        }

        if (
            entry.is_regular_file(typeEc) &&
            !typeEc
        )
        {
            const auto size =
                GetFileSize(entry.path());

            result.size += size;
            result.files++;

            result.filesToDelete.push_back(
                entry.path()
            );

            processedFiles++;

            if (progress && totalFiles > 0)
            {
                const double localProgress =
                    static_cast<double>(processedFiles) /
                    static_cast<double>(totalFiles);

                const int percent =
                    progressStart +
                    static_cast<int>(
                        localProgress *
                        (progressEnd - progressStart)
                    );

                progress(
                    std::clamp(
                        percent,
                        progressStart,
                        progressEnd
                    ),
                    category,
                    name
                );
            }
        }

        iterator.increment(ec);
    }

    if (progress)
    {
        progress(
            progressEnd,
            category,
            name
        );
    }

    return result;
}


// ============================================================
// BROWSER
// ============================================================

void Cleaner::ScanBrowser(
    std::vector<CategoryResult>& results,
    CleanCategory category,
    const std::wstring& name,
    const fs::path& root,
    const ScanProgressCallback& progress,
    int progressStart,
    int progressEnd)
{
    std::error_code ec;

    if (!fs::exists(root, ec) || ec)
    {
        if (progress)
        {
            progress(
                progressEnd,
                category,
                name
            );
        }

        return;
    }

    std::vector<fs::path> cacheFolders;

    fs::directory_iterator iterator(
        root,
        fs::directory_options::skip_permission_denied,
        ec
    );

    fs::directory_iterator end;

    while (iterator != end)
    {
        if (IsScanCancelled())
            return;

        if (ec)
        {
            ec.clear();
            iterator.increment(ec);
            continue;
        }

        const auto& entry = *iterator;

        std::error_code typeEc;

        if (
            !entry.is_directory(typeEc) ||
            typeEc
        )
        {
            iterator.increment(ec);
            continue;
        }

        const std::wstring folderName =
            entry.path().filename().wstring();

        if (
            folderName == L"Default" ||
            folderName.rfind(L"Profile ", 0) == 0 ||
            folderName.rfind(L"Guest Profile", 0) == 0
        )
        {
            std::error_code profileEc;

            fs::directory_iterator cacheIterator(
                entry.path(),
                fs::directory_options::skip_permission_denied,
                profileEc
            );

            fs::directory_iterator cacheEnd;

            while (cacheIterator != cacheEnd)
            {
                if (IsScanCancelled())
                    return;

                if (profileEc)
                {
                    profileEc.clear();
                    cacheIterator.increment(profileEc);
                    continue;
                }

                const auto& cacheEntry =
                    *cacheIterator;

                std::error_code cacheTypeEc;

                if (
                    cacheEntry.is_directory(cacheTypeEc) &&
                    !cacheTypeEc
                )
                {
                    const std::wstring cacheName =
                        cacheEntry.path()
                            .filename()
                            .wstring();

                    if (IsCacheDirectory(cacheName))
                    {
                        cacheFolders.push_back(
                            cacheEntry.path()
                        );
                    }
                }

                cacheIterator.increment(profileEc);
            }
        }

        iterator.increment(ec);
    }

    if (cacheFolders.empty())
    {
        if (progress)
        {
            progress(
                progressEnd,
                category,
                name
            );
        }

        return;
    }

    std::uint64_t totalFiles = 0;

    for (const auto& folder : cacheFolders)
    {
        if (IsScanCancelled())
            return;

        totalFiles +=
            CountFiles(
                folder,
                [this]()
                {
                    return IsScanCancelled();
                }
            );
    }

    std::uint64_t processedFiles = 0;

    for (const auto& folder : cacheFolders)
    {
        if (IsScanCancelled())
            return;

        CategoryResult result;

        result.category = category;
        result.name = name;

        std::error_code folderEc;

        fs::recursive_directory_iterator cacheIterator(
            folder,
            fs::directory_options::skip_permission_denied,
            folderEc
        );

        fs::recursive_directory_iterator cacheEnd;

        while (cacheIterator != cacheEnd)
        {
            if (IsScanCancelled())
                return;

            if (folderEc)
            {
                folderEc.clear();
                cacheIterator.increment(folderEc);
                continue;
            }

            const auto& cacheFile =
                *cacheIterator;

            std::error_code typeEc;

            if (cacheFile.is_symlink(typeEc))
            {
                cacheIterator.disable_recursion_pending();

                cacheIterator.increment(folderEc);
                continue;
            }

            if (
                cacheFile.is_regular_file(typeEc) &&
                !typeEc
            )
            {
                const auto size =
                    GetFileSize(
                        cacheFile.path()
                    );

                result.size += size;
                result.files++;

                result.filesToDelete.push_back(
                    cacheFile.path()
                );

                processedFiles++;

                if (
                    progress &&
                    totalFiles > 0
                )
                {
                    const double localProgress =
                        static_cast<double>(
                            processedFiles
                        ) /
                        static_cast<double>(
                            totalFiles
                        );

                    const int percent =
                        progressStart +
                        static_cast<int>(
                            localProgress *
                            (progressEnd - progressStart)
                        );

                    progress(
                        std::clamp(
                            percent,
                            progressStart,
                            progressEnd
                        ),
                        category,
                        name
                    );
                }
            }

            cacheIterator.increment(folderEc);
        }

        if (
            result.files > 0 ||
            result.size > 0
        )
        {
            results.push_back(
                std::move(result)
            );
        }
    }

    if (progress)
    {
        progress(
            progressEnd,
            category,
            name
        );
    }
}


// ============================================================
// FIREFOX
// ============================================================

void Cleaner::ScanFirefox(
    std::vector<CategoryResult>& results,
    const ScanProgressCallback& progress,
    int progressStart,
    int progressEnd)
{
    wchar_t localAppData[MAX_PATH]{};

    const DWORD length =
        GetEnvironmentVariableW(
            L"LOCALAPPDATA",
            localAppData,
            MAX_PATH
        );

    if (length == 0)
    {
        if (progress)
        {
            progress(
                progressEnd,
                CleanCategory::Firefox,
                L"Firefox"
            );
        }

        return;
    }

    const fs::path profiles =
        fs::path(localAppData) /
        L"Mozilla/Firefox/Profiles";

    std::error_code ec;

    if (!fs::exists(profiles, ec) || ec)
    {
        if (progress)
        {
            progress(
                progressEnd,
                CleanCategory::Firefox,
                L"Firefox"
            );
        }

        return;
    }

    std::vector<fs::path> caches;

    fs::directory_iterator iterator(
        profiles,
        fs::directory_options::skip_permission_denied,
        ec
    );

    fs::directory_iterator end;

    while (iterator != end)
    {
        if (IsScanCancelled())
            return;

        if (ec)
        {
            ec.clear();
            iterator.increment(ec);
            continue;
        }

        const auto& entry = *iterator;

        std::error_code typeEc;

        if (
            entry.is_directory(typeEc) &&
            !typeEc
        )
        {
            const fs::path cache =
                entry.path() / L"cache2";

            std::error_code cacheEc;

            if (
                fs::exists(cache, cacheEc) &&
                !cacheEc
            )
            {
                caches.push_back(cache);
            }
        }

        iterator.increment(ec);
    }

    std::uint64_t totalFiles = 0;

    for (const auto& cache : caches)
    {
        if (IsScanCancelled())
            return;

        totalFiles +=
            CountFiles(
                cache,
                [this]()
                {
                    return IsScanCancelled();
                }
            );
    }

    std::uint64_t processedFiles = 0;

    for (const auto& cache : caches)
    {
        if (IsScanCancelled())
            return;

        CategoryResult result;

        result.category =
            CleanCategory::Firefox;

        result.name =
            L"Firefox";

        std::error_code cacheEc;

        fs::recursive_directory_iterator cacheIterator(
            cache,
            fs::directory_options::skip_permission_denied,
            cacheEc
        );

        fs::recursive_directory_iterator cacheEnd;

        while (cacheIterator != cacheEnd)
        {
            if (IsScanCancelled())
                return;

            if (cacheEc)
            {
                cacheEc.clear();
                cacheIterator.increment(cacheEc);
                continue;
            }

            const auto& entry =
                *cacheIterator;

            std::error_code typeEc;

            if (entry.is_symlink(typeEc))
            {
                cacheIterator.disable_recursion_pending();

                cacheIterator.increment(cacheEc);
                continue;
            }

            if (
                entry.is_regular_file(typeEc) &&
                !typeEc
            )
            {
                const auto size =
                    GetFileSize(
                        entry.path()
                    );

                result.size += size;
                result.files++;

                result.filesToDelete.push_back(
                    entry.path()
                );

                processedFiles++;

                if (
                    progress &&
                    totalFiles > 0
                )
                {
                    const double localProgress =
                        static_cast<double>(
                            processedFiles
                        ) /
                        static_cast<double>(
                            totalFiles
                        );

                    const int percent =
                        progressStart +
                        static_cast<int>(
                            localProgress *
                            (progressEnd - progressStart)
                        );

                    progress(
                        std::clamp(
                            percent,
                            progressStart,
                            progressEnd
                        ),
                        CleanCategory::Firefox,
                        L"Firefox"
                    );
                }
            }

            cacheIterator.increment(cacheEc);
        }

        if (
            result.files > 0 ||
            result.size > 0
        )
        {
            results.push_back(
                std::move(result)
            );
        }
    }

    if (progress)
    {
        progress(
            progressEnd,
            CleanCategory::Firefox,
            L"Firefox"
        );
    }
}


// ============================================================
// CANCEL
// ============================================================

void Cleaner::PrepareScan()
{
    scanCancelled.store(false);
    scanCompleted.store(false);
}

void Cleaner::CancelScan()
{
    scanCancelled.store(true);
}

bool Cleaner::IsScanCancelled() const
{
    return scanCancelled.load();
}


// ============================================================
// DEEP SCAN
// ============================================================

std::vector<CategoryResult> Cleaner::Scan(
    const std::vector<CleanCategory>& categories,
    const ScanProgressCallback& progress)
{
    std::unique_lock<std::mutex> operationLock(operationMutex, std::try_to_lock);
    if (!operationLock.owns_lock())
        return {};

    scanCompleted.store(false);
    lastResults.clear();

    if (categories.empty())
        return lastResults;

    const int categoryCount =
        static_cast<int>(categories.size());

    int categoryIndex = 0;

    auto beginCategory =
        [&](CleanCategory)
        {
            const int start =
                (categoryIndex * 100) /
                categoryCount;

            const int end =
                ((categoryIndex + 1) * 100) /
                categoryCount;

            categoryIndex++;

            return std::pair<int, int>(
                start,
                end
            );
        };

    wchar_t localAppData[MAX_PATH]{};
    wchar_t appData[MAX_PATH]{};

    GetEnvironmentVariableW(
        L"LOCALAPPDATA",
        localAppData,
        MAX_PATH
    );

    GetEnvironmentVariableW(
        L"APPDATA",
        appData,
        MAX_PATH
    );

    if (IsSelected(
        categories,
        CleanCategory::UserTemp))
    {
        const auto range =
            beginCategory(
                CleanCategory::UserTemp
            );

        const fs::path temp = GetEnvironmentPath(L"TEMP");

        if (IsDedicatedTempDirectory(temp))
        {
            lastResults.push_back(
                ScanFolder(
                    CleanCategory::UserTemp,
                    L"Временные файлы",
                    temp,
                    progress,
                    range.first,
                    range.second
                )
            );
        }
        else if (progress)
        {
            progress(
                range.second,
                CleanCategory::UserTemp,
                L"Папка TEMP пропущена: путь не похож на отдельную временную папку"
            );
        }
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::WindowsTemp))
    {
        const auto range =
            beginCategory(
                CleanCategory::WindowsTemp
            );

        const fs::path windowsTemp =
            GetEnvironmentPath(L"WINDIR") / L"Temp";

        if (IsDedicatedTempDirectory(windowsTemp))
        {
            lastResults.push_back(
                ScanFolder(
                    CleanCategory::WindowsTemp,
                    L"Windows Temp",
                    windowsTemp,
                    progress,
                    range.first,
                    range.second
                )
            );
        }
        else if (progress)
        {
            progress(
                range.second,
                CleanCategory::WindowsTemp,
                L"Папка Windows Temp недоступна"
            );
        }
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Chrome))
    {
        const auto range =
            beginCategory(
                CleanCategory::Chrome
            );

        ScanBrowser(
            lastResults,
            CleanCategory::Chrome,
            L"Chrome",
            fs::path(localAppData) /
            L"Google/Chrome/User Data",
            progress,
            range.first,
            range.second
        );
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Edge))
    {
        const auto range =
            beginCategory(
                CleanCategory::Edge
            );

        ScanBrowser(
            lastResults,
            CleanCategory::Edge,
            L"Edge",
            fs::path(localAppData) /
            L"Microsoft/Edge/User Data",
            progress,
            range.first,
            range.second
        );
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Firefox))
    {
        const auto range =
            beginCategory(
                CleanCategory::Firefox
            );

        ScanFirefox(
            lastResults,
            progress,
            range.first,
            range.second
        );
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Opera))
    {
        const auto range =
            beginCategory(
                CleanCategory::Opera
            );

        const fs::path opera =
            fs::path(appData) /
            L"Opera Software/Opera Stable";

        if (fs::exists(opera))
        {
            const int third =
                (range.second - range.first) / 3;

            lastResults.push_back(
                ScanFolder(
                    CleanCategory::Opera,
                    L"Opera",
                    opera / L"Cache",
                    progress,
                    range.first,
                    range.first + third
                )
            );

            lastResults.push_back(
                ScanFolder(
                    CleanCategory::Opera,
                    L"Opera",
                    opera / L"Code Cache",
                    progress,
                    range.first + third,
                    range.first + third * 2
                )
            );

            lastResults.push_back(
                ScanFolder(
                    CleanCategory::Opera,
                    L"Opera",
                    opera / L"GPUCache",
                    progress,
                    range.first + third * 2,
                    range.second
                )
            );
        }
        else
        {
            if (progress)
            {
                progress(
                    range.second,
                    CleanCategory::Opera,
                    L"Opera"
                );
            }
        }
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::OperaGX))
    {
        const auto range =
            beginCategory(
                CleanCategory::OperaGX
            );

        const fs::path operaGX =
            fs::path(appData) /
            L"Opera Software/Opera GX Stable";

        if (fs::exists(operaGX))
        {
            const int third =
                (range.second - range.first) / 3;

            lastResults.push_back(
                ScanFolder(
                    CleanCategory::OperaGX,
                    L"Opera GX",
                    operaGX / L"Cache",
                    progress,
                    range.first,
                    range.first + third
                )
            );

            lastResults.push_back(
                ScanFolder(
                    CleanCategory::OperaGX,
                    L"Opera GX",
                    operaGX / L"Code Cache",
                    progress,
                    range.first + third,
                    range.first + third * 2
                )
            );

            lastResults.push_back(
                ScanFolder(
                    CleanCategory::OperaGX,
                    L"Opera GX",
                    operaGX / L"GPUCache",
                    progress,
                    range.first + third * 2,
                    range.second
                )
            );
        }
        else
        {
            if (progress)
            {
                progress(
                    range.second,
                    CleanCategory::OperaGX,
                    L"Opera GX"
                );
            }
        }
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Brave))
    {
        const auto range =
            beginCategory(
                CleanCategory::Brave
            );

        ScanBrowser(
            lastResults,
            CleanCategory::Brave,
            L"Brave",
            fs::path(localAppData) /
            L"BraveSoftware/Brave-Browser/User Data",
            progress,
            range.first,
            range.second
        );
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Vivaldi))
    {
        const auto range =
            beginCategory(
                CleanCategory::Vivaldi
            );

        ScanBrowser(
            lastResults,
            CleanCategory::Vivaldi,
            L"Vivaldi",
            fs::path(localAppData) /
            L"Vivaldi/User Data",
            progress,
            range.first,
            range.second
        );
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Yandex))
    {
        const auto range =
            beginCategory(
                CleanCategory::Yandex
            );

        ScanBrowser(
            lastResults,
            CleanCategory::Yandex,
            L"Яндекс Браузер",
            fs::path(localAppData) /
            L"Yandex/YandexBrowser/User Data",
            progress,
            range.first,
            range.second
        );
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::Arc))
    {
        const auto range =
            beginCategory(
                CleanCategory::Arc
            );

        ScanBrowser(
            lastResults,
            CleanCategory::Arc,
            L"Arc",
            fs::path(localAppData) /
            L"Arc/User Data",
            progress,
            range.first,
            range.second
        );
    }

    if (IsScanCancelled())
        return {};

    if (IsSelected(
        categories,
        CleanCategory::RecycleBin))
    {
        const auto range =
            beginCategory(
                CleanCategory::RecycleBin
            );

        SHQUERYRBINFO recycleInfo{};

        recycleInfo.cbSize =
            sizeof(SHQUERYRBINFO);

        if (
            SUCCEEDED(
                SHQueryRecycleBinW(
                    nullptr,
                    &recycleInfo
                )
            )
        )
        {
            CategoryResult result;

            result.category =
                CleanCategory::RecycleBin;

            result.name =
                L"Корзина";

            result.size =
                static_cast<std::uintmax_t>(
                    recycleInfo.i64Size
                );

            result.files =
                static_cast<std::uint64_t>(
                    recycleInfo.i64NumItems
                );

            lastResults.push_back(result);
        }

        if (progress)
        {
            progress(
                range.second,
                CleanCategory::RecycleBin,
                L"Корзина"
            );
        }
    }

    if (IsScanCancelled())
        return {};

    scanCompleted.store(true);

    if (progress)
    {
        progress(
            100,
            categories.back(),
            L"Готово"
        );
    }

    return lastResults;
}


// ============================================================
// QUICK SCAN
// ============================================================

std::vector<CategoryResult> Cleaner::QuickScan(
    const ScanProgressCallback& progress)
{
    std::unique_lock<std::mutex> operationLock(operationMutex, std::try_to_lock);
    if (!operationLock.owns_lock())
        return {};

    std::vector<CategoryResult> results;

    scanCompleted.store(false);
    lastResults.clear();

    if (progress)
    {
        progress(
            0,
            CleanCategory::UserTemp,
            L"Подготовка безопасной проверки..."
        );
    }

    if (IsScanCancelled())
        return {};

    const wchar_t* temp = _wgetenv(L"TEMP");
    if (temp && *temp)
    {
        const fs::path tempPath(temp);
        if (IsDedicatedTempDirectory(tempPath))
        {
            results.push_back(
                ScanFolder(
                    CleanCategory::UserTemp,
                    L"Временные файлы пользователя",
                    tempPath,
                    progress,
                    0,
                    18
                )
            );
        }
        else if (progress)
        {
            progress(18, CleanCategory::UserTemp,
                L"Папка TEMP пропущена: путь не похож на отдельную временную папку");
        }
    }

    if (IsScanCancelled())
        return {};

    const wchar_t* windowsDir = _wgetenv(L"WINDIR");
    if (windowsDir && *windowsDir)
    {
        results.push_back(
            ScanFolder(
                CleanCategory::WindowsTemp,
                L"Временные файлы Windows",
                fs::path(windowsDir) / L"Temp",
                progress,
                18,
                32
            )
        );
    }

    if (IsScanCancelled())
        return {};

    const wchar_t* localAppData = _wgetenv(L"LOCALAPPDATA");
    const wchar_t* roamingAppData = _wgetenv(L"APPDATA");

    if (localAppData && *localAppData)
    {
        const fs::path local(localAppData);

        ScanBrowser(results, CleanCategory::Chrome, L"Google Chrome",
            local / L"Google/Chrome/User Data", progress, 32, 40);
        if (IsScanCancelled()) return {};

        ScanBrowser(results, CleanCategory::Edge, L"Microsoft Edge",
            local / L"Microsoft/Edge/User Data", progress, 40, 48);
        if (IsScanCancelled()) return {};

        ScanFirefox(results, progress, 48, 56);
        if (IsScanCancelled()) return {};
    }

    if (roamingAppData && *roamingAppData)
    {
        const fs::path roaming(roamingAppData);

        auto scanOperaCache = [&](CleanCategory category,
                                  const std::wstring& name,
                                  const fs::path& browserRoot,
                                  int progressStart,
                                  int progressEnd)
        {
            const int segment = (progressEnd - progressStart) / 3;
            const std::array<std::wstring, 3> cacheNames =
            {
                L"Cache",
                L"Code Cache",
                L"GPUCache"
            };

            for (size_t i = 0; i < cacheNames.size(); ++i)
            {
                if (IsScanCancelled())
                    return;

                const int itemStart = progressStart + static_cast<int>(i) * segment;
                const int itemEnd = (i == 2) ? progressEnd : itemStart + segment;

                results.push_back(
                    ScanFolder(
                        category,
                        name,
                        browserRoot / cacheNames[i],
                        progress,
                        itemStart,
                        itemEnd
                    )
                );
            }
        };

        scanOperaCache(
            CleanCategory::Opera,
            L"Opera",
            roaming / L"Opera Software/Opera Stable",
            56,
            65
        );
        if (IsScanCancelled()) return {};

        scanOperaCache(
            CleanCategory::OperaGX,
            L"Opera GX",
            roaming / L"Opera Software/Opera GX Stable",
            65,
            74
        );
    }

    if (IsScanCancelled())
        return {};

    if (localAppData && *localAppData)
    {
        const fs::path local(localAppData);

        ScanBrowser(results, CleanCategory::Brave, L"Brave",
            local / L"BraveSoftware/Brave-Browser/User Data", progress, 74, 80);
        if (IsScanCancelled()) return {};

        ScanBrowser(results, CleanCategory::Vivaldi, L"Vivaldi",
            local / L"Vivaldi/User Data", progress, 80, 85);
        if (IsScanCancelled()) return {};

        ScanBrowser(results, CleanCategory::Yandex, L"Яндекс Браузер",
            local / L"Yandex/YandexBrowser/User Data", progress, 85, 91);
        if (IsScanCancelled()) return {};

        ScanBrowser(results, CleanCategory::Arc, L"Arc",
            local / L"Arc/User Data", progress, 91, 96);
        if (IsScanCancelled()) return {};
    }

    if (IsScanCancelled())
        return {};

    lastResults = results;
    scanCompleted.store(true);

    if (progress)
    {
        progress(
            100,
            CleanCategory::UserTemp,
            L"Безопасная проверка завершена"
        );
    }

    return lastResults;
}


// ============================================================
// CLEAN
// ============================================================

CleanupResult Cleaner::Clean(
    const std::vector<CleanCategory>& categories)
{
    std::unique_lock<std::mutex> operationLock(operationMutex, std::try_to_lock);
    if (!operationLock.owns_lock())
        return CleanupResult{};

    if (cleaningInProgress.exchange(true))
        return CleanupResult{};

    struct CleaningStateReset
    {
        std::atomic<bool>& cleaning;
        std::atomic<bool>& scanCompleted;

        ~CleaningStateReset()
        {
            scanCompleted.store(false);
            cleaning.store(false);
        }
    } stateReset{ cleaningInProgress, scanCompleted };

    if (!scanCompleted.load())
        return CleanupResult{};

    CleanupResult result;

    for (const auto category : categories)
    {
        if (category == CleanCategory::RecycleBin)
        {
            std::uintmax_t recycleSize = 0;
            std::uint64_t recycleFiles = 0;

            for (const auto& item : lastResults)
            {
                if (
                    item.category ==
                    CleanCategory::RecycleBin
                )
                {
                    recycleSize = item.size;
                    recycleFiles = item.files;
                    break;
                }
            }

            if (recycleFiles == 0)
                continue;

            const HRESULT hr =
                SHEmptyRecycleBinW(
                    nullptr,
                    nullptr,
                    SHERB_NOPROGRESSUI |
                    SHERB_NOSOUND
                );

            if (SUCCEEDED(hr))
            {
                result.freed += recycleSize;
                result.deleted += recycleFiles;
            }
            else
            {
                result.skipped += recycleFiles;
            }

            continue;
        }

        for (const auto& item : lastResults)
        {
            if (item.category != category)
                continue;

            for (const auto& file : item.filesToDelete)
            {
                if (!IsApprovedCleanupFile(file, category))
                {
                    result.skipped++;
                    continue;
                }

                std::error_code ec;

                const auto size =
                    GetFileSize(file);

                const bool removed =
                    fs::remove(file, ec);

                if (removed && !ec)
                {
                    result.freed += size;
                    result.deleted++;
                }
                else
                {
                    result.skipped++;
                }
            }
        }
    }

    return result;
}


// ============================================================
// QUICK CLEAN
// ============================================================

CleanupResult Cleaner::QuickClean()
{
    if (!scanCompleted.load())
        return CleanupResult{};

    const std::vector<CleanCategory> categories =
    {
        CleanCategory::UserTemp,
        CleanCategory::WindowsTemp,
        CleanCategory::Chrome,
        CleanCategory::Edge,
        CleanCategory::Firefox,
        CleanCategory::Opera,
        CleanCategory::OperaGX,
        CleanCategory::Brave,
        CleanCategory::Vivaldi,
        CleanCategory::Yandex,
        CleanCategory::Arc
    };

    return Clean(categories);
}