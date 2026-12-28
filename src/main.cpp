#include <windows.h>
#include <shlobj.h>
#include <wrl.h>
#include <WebView2.h>

#include "Cleaner.h"
#include "CleanupSafety.h"
#include "UpdateManager.h"
#include "Diagnostics.h"
#include <regex>

#include <atomic>
#include <algorithm>
#include <unordered_map>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <memory>
#include <mutex>
#include <functional>
#include <exception>
#include <utility>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

// ============================================================
// GLOBALS
// ============================================================

HWND g_hWnd = nullptr;

ComPtr<ICoreWebView2Controller> g_controller;
ComPtr<ICoreWebView2> g_webView;

Cleaner g_cleaner;
Cleaner g_quickCleaner;

std::atomic<bool> g_closing{ false };
std::atomic<bool> g_operationInProgress{ false };
std::atomic<bool> g_diskScanCancelled{ false };
std::mutex g_workersMutex;

struct ManagedWorker
{
    std::thread thread;
    std::shared_ptr<std::atomic<bool>> done;
};

std::vector<ManagedWorker> g_workers;

constexpr UINT WM_APP_WEB_MESSAGE =
    WM_APP + 1;

constexpr UINT WM_APP_SCAN_DONE =
    WM_APP + 2;

constexpr UINT WM_APP_CLEAN_DONE =
    WM_APP + 3;

constexpr UINT WM_APP_SCAN_CANCELLED =
    WM_APP + 4;

constexpr UINT WM_APP_QUICK_SCAN_DONE =
    WM_APP + 6;

constexpr UINT WM_APP_QUICK_SCAN_CANCELLED =
    WM_APP + 7;

constexpr UINT WM_APP_QUICK_CLEAN_DONE =
    WM_APP + 8;

// ============================================================
// HELPERS
// ============================================================

std::string WideToUtf8(
    const std::wstring& text
)
{
    if (text.empty())
        return {};

    int size =
        WideCharToMultiByte(
            CP_UTF8,
            0,
            text.data(),
            static_cast<int>(text.size()),
            nullptr,
            0,
            nullptr,
            nullptr
        );

    if (size <= 0)
        return {};

    std::string result(
        size,
        '\0'
    );

    WideCharToMultiByte(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        result.data(),
        size,
        nullptr,
        nullptr
    );

    return result;
}

std::wstring Utf8ToWide(
    const std::string& text
)
{
    if (text.empty())
        return {};

    int size =
        MultiByteToWideChar(
            CP_UTF8,
            0,
            text.data(),
            static_cast<int>(text.size()),
            nullptr,
            0
        );

    if (size <= 0)
        return {};

    std::wstring result(
        size,
        L'\0'
    );

    MultiByteToWideChar(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        result.data(),
        size
    );

    return result;
}

std::string JsonEscape(
    const std::string& value
)
{
    std::string result;

    for (char c : value)
    {
        switch (c)
        {
        case '"':
            result += "\\\"";
            break;

        case '\\':
            result += "\\\\";
            break;

        case '\n':
            result += "\\n";
            break;

        case '\r':
            result += "\\r";
            break;

        case '\t':
            result += "\\t";
            break;

        default:
            result += c;
            break;
        }
    }

    return result;
}

std::string JsonUnescape(const std::string& value)
{
    std::string result;
    result.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i)
    {
        if (value[i] != '\\' || i + 1 >= value.size())
        {
            result += value[i];
            continue;
        }
        const char escaped = value[++i];
        switch (escaped)
        {
        case '\\': result += '\\'; break;
        case '"': result += '"'; break;
        case '/': result += '/'; break;
        case 'n': result += '\n'; break;
        case 'r': result += '\r'; break;
        case 't': result += '\t'; break;
        default: result += escaped; break;
        }
    }
    return result;
}

const char* CategoryToString(
    CleanCategory category
)
{
    switch (category)
    {
    case CleanCategory::UserTemp:
        return "userTemp";

    case CleanCategory::WindowsTemp:
        return "windowsTemp";

    case CleanCategory::Chrome:
        return "chrome";

    case CleanCategory::Edge:
        return "edge";

    case CleanCategory::Firefox:
        return "firefox";

    case CleanCategory::Opera:
        return "opera";

    case CleanCategory::OperaGX:
        return "operaGX";

    case CleanCategory::Brave:
        return "brave";

    case CleanCategory::Vivaldi:
        return "vivaldi";

    case CleanCategory::Yandex:
        return "yandex";

    case CleanCategory::Arc:
        return "arc";

    case CleanCategory::RecycleBin:
        return "recycleBin";

    case CleanCategory::Downloads:
        return "downloads";

    default:
        return "unknown";
    }
}

std::vector<CleanCategory> AllCategories()
{
    return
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
        CleanCategory::Arc,
        CleanCategory::RecycleBin
    };
}

std::vector<CleanCategory> QuickCategories()
{
    return
    {
        CleanCategory::UserTemp,
        CleanCategory::WindowsTemp,
        CleanCategory::Chrome,
        CleanCategory::Edge
    };
}

// ============================================================
// SEND MESSAGE TO WEBVIEW
// Только UI thread!
// ============================================================

void SendMessageToWeb(
    const std::string& message
)
{
    if (g_closing ||
        !g_webView)
    {
        return;
    }

    std::wstring wide =
        Utf8ToWide(message);

    if (wide.empty())
        return;

    g_webView->PostWebMessageAsString(
        wide.c_str()
    );
}

// Фоновый поток вызывает эту функцию.
// WebView2 напрямую из фонового потока НЕ трогаем.

void QueueWebMessage(
    const std::string& message
)
{
    if (g_closing ||
        !g_hWnd)
    {
        return;
    }

    auto* copy =
        new std::string(message);

    if (!PostMessageW(
        g_hWnd,
        WM_APP_WEB_MESSAGE,
        0,
        reinterpret_cast<LPARAM>(copy)
    ))
    {
        delete copy;
    }
}

// Keep worker lifetimes inside the application lifetime.
// The UI thread owns the worker list; workers never mutate it.
void LaunchWorker(std::function<void()> task)
{
    std::lock_guard<std::mutex> lock(g_workersMutex);

    // Reap completed workers so repeated scans and update checks do not
    // accumulate joinable thread objects for the whole application session.
    for (auto it = g_workers.begin(); it != g_workers.end();)
    {
        if (it->done && it->done->load())
        {
            if (it->thread.joinable())
                it->thread.join();

            it = g_workers.erase(it);
        }
        else
        {
            ++it;
        }
    }

    auto done = std::make_shared<std::atomic<bool>>(false);
    g_workers.emplace_back();
    auto& worker = g_workers.back();
    worker.done = done;

    try
    {
        worker.thread = std::thread(
            [task = std::move(task), done]() mutable
            {
                try
                {
                    task();
                }
                catch (const std::exception&)
                {
                    QueueWebMessage(
                        R"({"type":"error","message":"Внутренняя ошибка фоновой операции."})"
                    );
                }
                catch (...)
                {
                    QueueWebMessage(
                        R"({"type":"error","message":"Неизвестная ошибка фоновой операции."})"
                    );
                }

                done->store(true);
            }
        );
    }
    catch (...)
    {
        g_workers.pop_back();
        throw;
    }
}

bool LaunchOperation(
    std::function<void()> task,
    std::function<void()> prepare = {})
{
    bool expected = false;
    if (!g_operationInProgress.compare_exchange_strong(expected, true))
    {
        QueueWebMessage(
            R"({"type":"error","message":"Дождитесь завершения текущей операции."})"
        );
        return false;
    }

    try
    {
        if (prepare)
            prepare();

        LaunchWorker(
            [task = std::move(task)]() mutable
            {
                struct OperationReset
                {
                    ~OperationReset()
                    {
                        g_operationInProgress.store(false);
                    }
                } reset;

                task();
            }
        );
        return true;
    }
    catch (...)
    {
        g_operationInProgress.store(false);
        QueueWebMessage(
            R"({"type":"error","message":"Не удалось запустить фоновую операцию."})"
        );
        return false;
    }
}

// ============================================================
// PROGRESS LIMITER
// ============================================================

class ProgressLimiter
{
public:

    bool ShouldSend(
        int percent
    )
    {
        auto now =
            std::chrono::steady_clock::now();

        if (percent >= 100)
        {
            lastPercent = percent;
            lastTime = now;
            return true;
        }

        if (percent == lastPercent)
            return false;

        auto elapsed =
            std::chrono::duration_cast<
                std::chrono::milliseconds
            >(now - lastTime).count();

        if (elapsed < 100)
            return false;

        lastPercent = percent;
        lastTime = now;

        return true;
    }

private:

    int lastPercent = -1;

    std::chrono::steady_clock::time_point lastTime =
        std::chrono::steady_clock::now();
};

// ============================================================
// RESULTS
// ============================================================

std::string CategoryResultToJson(
    const CategoryResult& result
)
{
    std::ostringstream json;

    json
        << "{"
        << "\"category\":\""
        << CategoryToString(
            result.category
        )
        << "\","
        << "\"name\":\""
        << JsonEscape(
            WideToUtf8(result.name)
        )
        << "\","
        << "\"size\":"
        << result.size
        << ","
        << "\"files\":"
        << result.files;
    if (result.category == CleanCategory::Downloads)
    {
        json << ",\"items\":[";
        const size_t limit = std::min<size_t>(result.filesToDelete.size(), 500);
        for (size_t i = 0; i < limit; ++i)
        {
            if (i) json << ",";
            std::error_code sizeError;
            const auto fileSize = std::filesystem::file_size(result.filesToDelete[i], sizeError);
            json << "{\"path\":\"" << JsonEscape(WideToUtf8(result.filesToDelete[i].wstring()))
                 << "\",\"size\":" << (sizeError ? 0 : fileSize) << "}";
        }
        json << "]";
    }
    json << "}";

    return json.str();
}

std::string ResultsToJson(
    const std::vector<CategoryResult>& results
)
{
    std::ostringstream json;

    json << "[";

    for (size_t i = 0;
         i < results.size();
         ++i)
    {
        if (i > 0)
            json << ",";

        json <<
            CategoryResultToJson(
                results[i]
            );
    }

    json << "]";

    return json.str();
}

// ============================================================
// NORMAL SCAN
// ============================================================

void StartScan(
    const std::vector<CleanCategory>& categories
)
{
    if (g_closing)
        return;

    LaunchOperation(
        [categories]()
        {
            QueueWebMessage(
                R"({"type":"scanStarted"})"
            );

            ProgressLimiter limiter;

            auto results =
                g_cleaner.Scan(
                    categories,
                    [&](
                        int percent,
                        CleanCategory category,
                        const std::wstring& name
                    )
                    {
                        if (g_closing)
                            return;

                        if (!limiter.ShouldSend(
                            percent
                        ))
                        {
                            return;
                        }

                        std::ostringstream json;

                        json
                            << "{"
                            << "\"type\":\"scanProgress\","
                            << "\"percent\":"
                            << percent
                            << ","
                            << "\"category\":\""
                            << CategoryToString(
                                category
                            )
                            << "\","
                            << "\"name\":\""
                            << JsonEscape(
                                WideToUtf8(name)
                            )
                            << "\""
                            << "}";

                        QueueWebMessage(
                            json.str()
                        );
                    }
                );

            if (g_closing)
                return;

            if (g_cleaner.IsScanCancelled())
            {
                PostMessageW(
                    g_hWnd,
                    WM_APP_SCAN_CANCELLED,
                    0,
                    0
                );

                return;
            }

            std::ostringstream json;

            json
                << "{"
                << "\"type\":\"scanResult\","
                << "\"results\":"
                << ResultsToJson(results)
                << "}";

            QueueWebMessage(
                json.str()
            );

            PostMessageW(
                g_hWnd,
                WM_APP_SCAN_DONE,
                0,
                0
            );
        },
        []()
        {
            g_cleaner.PrepareScan();
        }
    );
}

// ============================================================
// QUICK SCAN
// ============================================================

void StartQuickScan()
{
    if (g_closing)
        return;

    LaunchOperation(
        []()
        {
            QueueWebMessage(
                R"({"type":"quickScanStarted"})"
            );

            ProgressLimiter limiter;

            auto results =
                g_quickCleaner.QuickScan(
                    [&](
                        int percent,
                        CleanCategory category,
                        const std::wstring& name
                    )
                    {
                        if (g_closing)
                            return;

                        if (!limiter.ShouldSend(
                            percent
                        ))
                        {
                            return;
                        }

                        std::ostringstream json;

                        json
                            << "{"
                            << "\"type\":\"quickScanProgress\","
                            << "\"percent\":"
                            << percent
                            << ","
                            << "\"category\":\""
                            << CategoryToString(
                                category
                            )
                            << "\","
                            << "\"name\":\""
                            << JsonEscape(
                                WideToUtf8(name)
                            )
                            << "\""
                            << "}";

                        QueueWebMessage(
                            json.str()
                        );
                    }
                );

            if (g_closing)
                return;

            if (g_quickCleaner.IsScanCancelled())
            {
                PostMessageW(
                    g_hWnd,
                    WM_APP_QUICK_SCAN_CANCELLED,
                    0,
                    0
                );

                return;
            }

            std::ostringstream json;

            json
                << "{"
                << "\"type\":\"quickScanResult\","
                << "\"results\":"
                << ResultsToJson(results)
                << "}";

            QueueWebMessage(
                json.str()
            );

            PostMessageW(
                g_hWnd,
                WM_APP_QUICK_SCAN_DONE,
                0,
                0
            );
        },
        []()
        {
            g_quickCleaner.PrepareScan();
        }
    );
}

// ============================================================
// CLEAN
// ============================================================

void StartClean(
    const std::vector<CleanCategory>& categories
)
{
    if (g_closing)
        return;

    LaunchOperation(
        [categories]()
        {
            QueueWebMessage(
                R"({"type":"cleanStarted"})"
            );

            ProgressLimiter limiter;
            CleanupResult result = g_cleaner.Clean(categories,
                [&](int percent, CleanCategory category, const std::wstring& name,
                    std::uint64_t processed, std::uint64_t total)
                {
                    if (!limiter.ShouldSend(percent)) return;
                    std::ostringstream progressJson;
                    progressJson << "{\"type\":\"cleanProgress\",\"percent\":" << percent
                        << ",\"category\":\"" << CategoryToString(category)
                        << "\",\"name\":\"" << JsonEscape(WideToUtf8(name))
                        << "\",\"processed\":" << processed << ",\"total\":" << total << "}";
                    QueueWebMessage(progressJson.str());
                });

            if (g_closing)
                return;

            std::ostringstream json;

            json
                << "{"
                << "\"type\":\"cleanResult\","
                << "\"freed\":"
                << result.freed
                << ","
                << "\"deleted\":"
                << result.deleted
                << ","
                << "\"skipped\":"
                << result.skipped
                << ",\"deletedItems\":[";
            const size_t deletedLimit = std::min<size_t>(result.deletedPaths.size(), 500);
            for (size_t i = 0; i < deletedLimit; ++i)
            {
                if (i) json << ",";
                json << "\"" << JsonEscape(WideToUtf8(result.deletedPaths[i].wstring())) << "\"";
            }
            json << "],\"deletedItemsTruncated\":" << (result.deletedPaths.size() > deletedLimit ? "true" : "false") << "}";

            QueueWebMessage(
                json.str()
            );

            PostMessageW(
                g_hWnd,
                WM_APP_CLEAN_DONE,
                0,
                0
            );
        }
    );
}

void StartQuickClean()
{
    if (g_closing)
        return;

    LaunchOperation(
        []()
        {
            QueueWebMessage(
                R"({"type":"quickCleanStarted"})"
            );

            ProgressLimiter limiter;
            CleanupResult result = g_quickCleaner.QuickClean(
                [&](int percent, CleanCategory category, const std::wstring& name,
                    std::uint64_t processed, std::uint64_t total)
                {
                    if (!limiter.ShouldSend(percent)) return;
                    std::ostringstream progressJson;
                    progressJson << "{\"type\":\"quickCleanProgress\",\"percent\":" << percent
                        << ",\"category\":\"" << CategoryToString(category)
                        << "\",\"name\":\"" << JsonEscape(WideToUtf8(name))
                        << "\",\"processed\":" << processed << ",\"total\":" << total << "}";
                    QueueWebMessage(progressJson.str());
                });

            if (g_closing)
                return;

            std::ostringstream json;

            json
                << "{"
                << "\"type\":\"quickCleanResult\","
                << "\"freed\":"
                << result.freed
                << ","
                << "\"deleted\":"
                << result.deleted
                << ","
                << "\"skipped\":"
                << result.skipped
                << "}";

            QueueWebMessage(
                json.str()
            );

            PostMessageW(
                g_hWnd,
                WM_APP_QUICK_CLEAN_DONE,
                0,
                0
            );
        }
    );
}

// ============================================================
// DRIVE ANALYZER
// ============================================================

std::string GetDrivesJson()
{
    std::ostringstream json;
    json << "{\"type\":\"driveList\",\"drives\":[";
    bool first = true;
    const DWORD mask = GetLogicalDrives();
    for (wchar_t letter = L'A'; letter <= L'Z'; ++letter)
    {
        if (!(mask & (1u << (letter - L'A'))))
            continue;
        wchar_t root[] = { letter, L':', L'\\', L'\0' };
        const UINT driveType = GetDriveTypeW(root);
        if (driveType == DRIVE_NO_ROOT_DIR)
            continue;
        ULARGE_INTEGER available{}, total{}, free{};
        const BOOL ok = GetDiskFreeSpaceExW(root, &available, &total, &free);
        if (!first) json << ",";
        first = false;
        json << "{\"path\":\"" << static_cast<char>(letter) << ":\","
             << "\"type\":\"" << (driveType == DRIVE_FIXED ? "Локальный диск" :
                                   driveType == DRIVE_REMOVABLE ? "Съёмный диск" :
                                   driveType == DRIVE_REMOTE ? "Сетевой диск" : "Другой") << "\","
             << "\"total\":" << (ok ? total.QuadPart : 0) << ","
             << "\"free\":" << (ok ? free.QuadPart : 0) << "}";
    }
    json << "]}";
    return json.str();
}

std::wstring BrowseForFolder(HWND owner)
{
    BROWSEINFOW info{};
    info.hwndOwner = owner;
    info.lpszTitle = L"Выберите папку для анализа";
    info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    PIDLIST_ABSOLUTE selected = SHBrowseForFolderW(&info);
    if (!selected)
        return {};

    wchar_t path[MAX_PATH]{};
    const bool ok = SHGetPathFromIDListW(selected, path) != FALSE;
    CoTaskMemFree(selected);
    return ok ? std::wstring(path) : std::wstring{};
}

void StartDriveScan(const std::wstring& requestedRoot, bool includeHidden = true)
{
    if (g_closing) return;
    std::wstring normalizedRequest = requestedRoot;
    if (normalizedRequest.size() == 2 && normalizedRequest[1] == L':')
        normalizedRequest += L"\\";
    std::filesystem::path root(normalizedRequest);
    std::error_code rootError;
    const DWORD attributes = GetFileAttributesW(root.c_str());
    if (root.empty() || !root.is_absolute() ||
        attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
        !std::filesystem::is_directory(root, rootError) || rootError)
    {
        QueueWebMessage(R"({"type":"error","message":"Выберите доступную обычную папку или диск. Символические ссылки в качестве корня не поддерживаются."})");
        return;
    }
    root = root.lexically_normal();

    g_diskScanCancelled.store(false);
    LaunchOperation([root, includeHidden]()
    {
        QueueWebMessage(R"({"type":"driveScanStarted"})");
        struct FileEntry { std::filesystem::path path; std::uintmax_t size = 0; };
        std::vector<FileEntry> largestFiles;
        std::unordered_map<std::wstring, std::uintmax_t> folderSizes;
        std::uint64_t scannedFiles = 0;
        std::uintmax_t totalBytes = 0;
        std::error_code ec;
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, ec), end;
        while (it != end && !g_closing && !g_diskScanCancelled.load())
        {
            if (ec) { ec.clear(); it.increment(ec); continue; }
            const auto entry = *it;
            const DWORD itemAttributes = GetFileAttributesW(entry.path().c_str());
            if (itemAttributes == INVALID_FILE_ATTRIBUTES)
            {
                it.increment(ec);
                continue;
            }
            const bool hiddenOrSystem =
                (itemAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
            if (!includeHidden && hiddenOrSystem)
            {
                std::error_code dirEc;
                if (entry.is_directory(dirEc))
                    it.disable_recursion_pending();
                it.increment(ec);
                continue;
            }

            std::error_code typeEc;
            if (entry.is_symlink(typeEc) ||
                (itemAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                it.disable_recursion_pending();
                it.increment(ec);
                continue;
            }
            if (entry.is_regular_file(typeEc) && !typeEc)
            {
                const auto size = entry.file_size(typeEc);
                if (!typeEc)
                {
                    totalBytes += size;
                    ++scannedFiles;
                    auto relative = entry.path().lexically_relative(root);
                    auto parent = relative.parent_path();
                    if (parent.empty())
                        folderSizes[L"(Файлы в корне)"] += size;
                    else
                    {
                        while (!parent.empty() && parent != L".")
                        {
                            folderSizes[parent.wstring()] += size;
                            parent = parent.parent_path();
                        }
                    }
                    largestFiles.push_back({entry.path(), size});
                    if (largestFiles.size() > 200)
                    {
                        std::nth_element(largestFiles.begin(), largestFiles.begin()+100, largestFiles.end(),
                            [](const FileEntry& a, const FileEntry& b){ return a.size > b.size; });
                        largestFiles.resize(100);
                    }
                    if (scannedFiles % 2000 == 0)
                    {
                        std::ostringstream p;
                        p << "{\"type\":\"driveScanProgress\",\"files\":" << scannedFiles
                          << ",\"bytes\":" << totalBytes << "}";
                        QueueWebMessage(p.str());
                    }
                }
            }
            it.increment(ec);
        }

        if (g_diskScanCancelled.load())
        {
            QueueWebMessage(R"({"type":"driveScanCancelled"})");
            return;
        }

        std::sort(largestFiles.begin(), largestFiles.end(),
            [](const FileEntry& a, const FileEntry& b){ return a.size > b.size; });
        std::vector<std::pair<std::wstring,std::uintmax_t>> folders(folderSizes.begin(), folderSizes.end());
        std::sort(folders.begin(), folders.end(),
            [](const auto& a, const auto& b){ return a.second > b.second; });
        std::ostringstream json;
        json << "{\"type\":\"driveScanResult\",\"root\":\"" << JsonEscape(WideToUtf8(root.wstring()))
             << "\",\"files\":" << scannedFiles << ",\"bytes\":" << totalBytes << ",\"folders\":[";
        for (size_t i=0; i<folders.size() && i<100; ++i)
        {
            if(i) json << ",";
            const auto absoluteFolder = folders[i].first == L"(Файлы в корне)"
                ? root : root / std::filesystem::path(folders[i].first);
            const auto purpose = CleanupSafety::ProtectedSystemFolderPurpose(absoluteFolder);
            json << "{\"name\":\"" << JsonEscape(WideToUtf8(folders[i].first))
                 << "\",\"bytes\":" << folders[i].second
                 << ",\"protected\":" << (purpose.empty() ? "false" : "true")
                 << ",\"purpose\":\"" << JsonEscape(WideToUtf8(purpose)) << "\"}";
        }
        json << "],\"largestFiles\":[";
        for (size_t i=0; i<largestFiles.size() && i<100; ++i)
        {
            if(i) json << ",";
            json << "{\"path\":\"" << JsonEscape(WideToUtf8(largestFiles[i].path.wstring()))
                 << "\",\"bytes\":" << largestFiles[i].size << "}";
        }
        json << "]}";
        QueueWebMessage(json.str());
    });
}

// ============================================================
// WEB MESSAGE
// ============================================================

void HandleWebMessage(
    const std::wstring& message
)
{
    if (g_closing)
        return;

    std::string msg =
        WideToUtf8(message);

    std::string command;
    std::string requestedPath;
    std::vector<CleanCategory> selectedCategories;

    // --------------------------------------------------------
    // Selected categories from the UI: "scan:0,2,11" / "clean:0,2,11"
    // --------------------------------------------------------

    auto parseSelectedCategories =
        [&](const std::string& prefix) -> bool
        {
            if (msg.rfind(prefix, 0) != 0)
                return false;

            std::stringstream input(msg.substr(prefix.length()));
            std::string token;

            while (std::getline(input, token, ','))
            {
                if (token.empty())
                    return false;

                try
                {
                    size_t parsed = 0;
                    const int value = std::stoi(token, &parsed);

                    if (parsed != token.size() || value < 0 || value > 12)
                        return false;

                    selectedCategories.push_back(
                        static_cast<CleanCategory>(value)
                    );
                }
                catch (...)
                {
                    return false;
                }
            }

            return !selectedCategories.empty();
        };

    if (msg.rfind("scan:", 0) == 0)
    {
        command = parseSelectedCategories("scan:")
            ? "scanselected"
            : "invalidselection";
    }
    else if (msg.rfind("clean:", 0) == 0)
    {
        command = parseSelectedCategories("clean:")
            ? "cleanselected"
            : "invalidselection";
    }

    // --------------------------------------------------------
    // Direct command
    // --------------------------------------------------------

    else if (
        msg == "quickScan" ||
        msg == "quickClean" ||
        msg == "scan" ||
        msg == "clean" ||
        msg == "cancelScan" ||
        msg == "scanQuick" ||
        msg == "startQuickScan" ||
        msg == "startQuickClean" ||
        msg == "startScan" ||
        msg == "startClean"
    )
    {
        command = msg;
    }

    // --------------------------------------------------------
    // JSON command
    // --------------------------------------------------------

    else if (
        !msg.empty() &&
        msg.front() == '{'
    )
    {
        auto Extract =
            [&](const std::string& key)
            -> std::string
            {
                std::string pattern =
                    "\"" + key + "\"";

                size_t pos =
                    msg.find(pattern);

                if (pos == std::string::npos)
                    return {};

                pos =
                    msg.find(
                        ':',
                        pos + pattern.length()
                    );

                if (pos == std::string::npos)
                    return {};

                pos++;

                while (
                    pos < msg.size() &&
                    std::isspace(
                        static_cast<unsigned char>(
                            msg[pos]
                        )
                    )
                )
                {
                    pos++;
                }

                if (
                    pos < msg.size() &&
                    msg[pos] == '"'
                )
                {
                    pos++;

                    size_t end =
                        msg.find(
                            '"',
                            pos
                        );

                    if (
                        end !=
                        std::string::npos
                    )
                    {
                        return msg.substr(
                            pos,
                            end - pos
                        );
                    }
                }

                return {};
            };

        command =
            Extract("type");

        if (command.empty())
            command = Extract("action");

        if (command.empty())
            command = Extract("command");
        requestedPath = JsonUnescape(Extract("path"));
    }

    // --------------------------------------------------------
    // Normalize
    // --------------------------------------------------------

    for (char& c : command)
    {
        c =
            static_cast<char>(
                std::tolower(
                    static_cast<unsigned char>(c)
                )
            );
    }

    // A single native operation gate protects the entire application.
    // UI disabling is convenience only; this guard also rejects forged or stale WebView commands.
    if (g_operationInProgress.load() &&
        command != "cancelscan" &&
        command != "canceldiskscan")
    {
        QueueWebMessage(
            R"({"type":"error","message":"Сейчас выполняется другая операция. Дождитесь её завершения или остановите сканирование."})"
        );
        return;
    }

    // --------------------------------------------------------
    // SELECTED CATEGORY OPERATIONS
    if (command == "scanselected")
    {
        StartScan(selectedCategories);
        return;
    }

    if (command == "cleanselected")
    {
        StartClean(selectedCategories);
        return;
    }

    if (command == "invalidselection")
    {
        QueueWebMessage(
            R"({"type":"error","message":"Выбраны некорректные категории. Обновите интерфейс и повторите попытку."})"
        );
        return;
    }

    // --------------------------------------------------------
    // SYSTEM DIAGNOSTICS
    if (command == "rundiagnostics" || command == "diagnostics")
    {
        LaunchOperation([]()
        {
            QueueWebMessage(R"({"type":"diagnosticsStarted"})");
            const std::string result = RunSystemDiagnostics();
            if (!g_closing) QueueWebMessage(result);
        });
        return;
    }

    // --------------------------------------------------------
    // DRIVE ANALYZER
    if (command == "pickfolder")
    {
        const std::wstring selected = BrowseForFolder(g_hWnd);
        if (selected.empty())
            SendMessageToWeb(R"({"type":"folderPickCancelled"})");
        else
            SendMessageToWeb("{\"type\":\"folderPicked\",\"path\":\"" +
                JsonEscape(WideToUtf8(selected)) + "\"}");
        return;
    }
    if (command == "canceldiskscan")
    {
        g_diskScanCancelled.store(true);
        return;
    }
    if (command == "getdrives")
    {
        QueueWebMessage(GetDrivesJson());
        return;
    }
    if (command == "scandrive")
    {
        StartDriveScan(Utf8ToWide(requestedPath), msg.find("\"includeHidden\":false") == std::string::npos);
        return;
    }

    // APPLICATION UPDATES
    if (command == "checkupdates")
    {
        LaunchWorker([](){ QueueWebMessage(CheckForUpdatesJson()); });
        return;
    }
    if (command == "downloadupdate")
    {
        std::regex urlRe("\\\"url\\\"\\s*:\\s*\\\"([^\\\"]+)\\\"");
        std::regex checksumRe("\\\"checksumUrl\\\"\\s*:\\s*\\\"([^\\\"]+)\\\"");
        std::smatch urlMatch;
        std::smatch checksumMatch;

        if (std::regex_search(msg, urlMatch, urlRe) &&
            std::regex_search(msg, checksumMatch, checksumRe))
        {
            const std::string url = urlMatch[1].str();
            const std::string checksumUrl = checksumMatch[1].str();

            LaunchWorker([url, checksumUrl](){
                QueueWebMessage(R"({"type":"updateDownloadStarted"})");
                if (!DownloadAndInstallUpdate(url, checksumUrl, g_hWnd))
                    QueueWebMessage(R"({"type":"updateDownloadError","message":"Не удалось проверить, загрузить или установить обновление. Текущая версия сохранена."})");
            });
        }
        else
        {
            QueueWebMessage(
                R"({"type":"updateDownloadError","message":"Не удалось проверить ссылку и контрольную сумму обновления."})"
            );
        }
        return;
    }

    // QUICK SCAN
    // --------------------------------------------------------

    if (
        command == "quickscan" ||
        command == "startquickscan" ||
        command == "scanquick" ||
        command == "quick_scan"
    )
    {
        StartQuickScan();
        return;
    }

    // --------------------------------------------------------
    // QUICK CLEAN
    // --------------------------------------------------------

    if (
        command == "quickclean" ||
        command == "startquickclean" ||
        command == "quick_clean"
    )
    {
        StartQuickClean();
        return;
    }

    // --------------------------------------------------------
    // DEEP SCAN
    // --------------------------------------------------------

    if (
        command == "scan" ||
        command == "startscan" ||
        command == "deepscan" ||
        command == "startdeepscan"
    )
    {
        StartScan(
            AllCategories()
        );

        return;
    }

    // --------------------------------------------------------
    // QUICK/SELECTED SCAN
    // --------------------------------------------------------

    if (
        command == "scanquick"
    )
    {
        StartScan(
            QuickCategories()
        );

        return;
    }

    // --------------------------------------------------------
    // DEEP CLEAN
    // --------------------------------------------------------

    if (
        command == "clean" ||
        command == "startclean" ||
        command == "deepclean" ||
        command == "startdeepclean"
    )
    {
        StartClean(
            AllCategories()
        );

        return;
    }

    // --------------------------------------------------------
    // CANCEL
    // --------------------------------------------------------

    if (
        command == "cancelscan" ||
        command == "cancel" ||
        command == "stopscan"
    )
    {
        g_cleaner.CancelScan();
        g_quickCleaner.CancelScan();

        return;
    }

    // --------------------------------------------------------
    // UNKNOWN
    // --------------------------------------------------------

    std::ostringstream json;

    json
        << "{"
        << "\"type\":\"error\","
        << "\"message\":\"Unknown command: "
        << JsonEscape(msg)
        << "\""
        << "}";

    QueueWebMessage(
        json.str()
    );
}

// ============================================================
// RESIZE
// ============================================================

void ResizeWebView()
{
    if (
        !g_controller ||
        !g_hWnd
    )
    {
        return;
    }

    RECT bounds{};

    GetClientRect(
        g_hWnd,
        &bounds
    );

    g_controller->put_Bounds(
        bounds
    );
}

// ============================================================
// WINDOW
// ============================================================

LRESULT CALLBACK WindowProc(
    HWND hwnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam
)
{
    switch (msg)
    {
    // --------------------------------------------------------
    // WebView message from worker thread
    // --------------------------------------------------------

    case WM_APP_WEB_MESSAGE:
    {
        auto* message =
            reinterpret_cast<std::string*>(
                lParam
            );

        if (message)
        {
            SendMessageToWeb(
                *message
            );

            delete message;
        }

        return 0;
    }

    // --------------------------------------------------------
    // Resize
    // --------------------------------------------------------

    case WM_SIZE:

        ResizeWebView();

        return 0;

    // --------------------------------------------------------
    // Scan cancelled
    // --------------------------------------------------------

    case WM_APP_SCAN_CANCELLED:

        SendMessageToWeb(
            R"({"type":"scanCancelled"})"
        );

        return 0;

    // --------------------------------------------------------
    // Quick scan cancelled
    // --------------------------------------------------------

    case WM_APP_QUICK_SCAN_CANCELLED:

        SendMessageToWeb(
            R"({"type":"quickScanCancelled"})"
        );

        return 0;

    // --------------------------------------------------------
    // Close
    // --------------------------------------------------------

    case WM_CLOSE:

        g_closing = true;

        g_cleaner.CancelScan();
        g_quickCleaner.CancelScan();

        DestroyWindow(
            hwnd
        );

        return 0;

    // --------------------------------------------------------
    // Destroy
    // --------------------------------------------------------

    case WM_DESTROY:

        g_closing = true;

        // Stop accepting work, then wait for every worker before process teardown.
        {
            std::vector<ManagedWorker> workers;
            {
                std::lock_guard<std::mutex> lock(g_workersMutex);
                workers.swap(g_workers);
            }

            for (auto& worker : workers)
            {
                if (worker.thread.joinable())
                    worker.thread.join();
            }
        }

        g_webView.Reset();
        g_controller.Reset();

        PostQuitMessage(
            0
        );

        return 0;
    }

    return DefWindowProcW(
        hwnd,
        msg,
        wParam,
        lParam
    );
}

// ============================================================
// MAIN
// ============================================================

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE,
    PWSTR,
    int nCmdShow
)
{
    // Per-monitor v2 prevents Windows bitmap-scaling the WebView and softening text.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HRESULT hr =
        CoInitializeEx(
            nullptr,
            COINIT_APARTMENTTHREADED
        );

    if (FAILED(hr))
        return 1;

    const wchar_t CLASS_NAME[] =
        L"PC_Cleaner_Window";

    WNDCLASSW wc{};

    wc.lpfnWndProc =
        WindowProc;

    wc.hInstance =
        hInstance;

    wc.lpszClassName =
        CLASS_NAME;

    wc.hCursor =
        LoadCursorW(
            nullptr,
            MAKEINTRESOURCEW(32512)
        );

    RegisterClassW(
        &wc
    );

    g_hWnd =
        CreateWindowExW(
            0,
            CLASS_NAME,
            L"PC Cleaner",
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            1280,
            800,
            nullptr,
            nullptr,
            hInstance,
            nullptr
        );

    if (!g_hWnd)
    {
        CoUninitialize();
        return 1;
    }

    ShowWindow(
        g_hWnd,
        nCmdShow
    );

    UpdateWindow(
        g_hWnd
    );

    // --------------------------------------------------------
    // WebView2
    // --------------------------------------------------------

    hr =
        CreateCoreWebView2EnvironmentWithOptions(
            nullptr,
            nullptr,
            nullptr,

            Microsoft::WRL::Callback<
                ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler
            >(
                [](
                    HRESULT result,
                    ICoreWebView2Environment* environment
                )
                -> HRESULT
                {
                    if (
                        FAILED(result) ||
                        !environment ||
                        g_closing
                    )
                    {
                        return E_FAIL;
                    }

                    return
                        environment->CreateCoreWebView2Controller(
                            g_hWnd,

                            Microsoft::WRL::Callback<
                                ICoreWebView2CreateCoreWebView2ControllerCompletedHandler
                            >(
                                [](
                                    HRESULT result,
                                    ICoreWebView2Controller* controller
                                )
                                -> HRESULT
                                {
                                    if (
                                        FAILED(result) ||
                                        !controller ||
                                        g_closing
                                    )
                                    {
                                        return E_FAIL;
                                    }

                                    g_controller =
                                        controller;

                                    HRESULT hr =
                                        g_controller->get_CoreWebView2(
                                            &g_webView
                                        );

                                    if (FAILED(hr))
                                        return hr;

                                    // --------------------------------------------
                                    // WebMessageReceived
                                    // --------------------------------------------

                                    g_webView->
                                        add_WebMessageReceived(
                                            Microsoft::WRL::Callback<
                                                ICoreWebView2WebMessageReceivedEventHandler
                                            >(
                                                [](
                                                    ICoreWebView2*,
                                                    ICoreWebView2WebMessageReceivedEventArgs* args
                                                )
                                                -> HRESULT
                                                {
                                                    if (
                                                        !args ||
                                                        g_closing
                                                    )
                                                    {
                                                        return S_OK;
                                                    }

                                                    LPWSTR message =
                                                        nullptr;

                                                    HRESULT hr =
                                                        args->
                                                        TryGetWebMessageAsString(
                                                            &message
                                                        );

                                                    if (
                                                        SUCCEEDED(hr) &&
                                                        message
                                                    )
                                                    {
                                                        HandleWebMessage(
                                                            std::wstring(
                                                                message
                                                            )
                                                        );

                                                        CoTaskMemFree(
                                                            message
                                                        );
                                                    }

                                                    return S_OK;
                                                }
                                            ).Get(),
                                            nullptr
                                        );

                                    // --------------------------------------------
                                    // Bounds
                                    // --------------------------------------------

                                    ResizeWebView();

                                    // --------------------------------------------
                                    // UI path
                                    // --------------------------------------------

                                    wchar_t exePath[MAX_PATH]{};

                                    GetModuleFileNameW(
                                        nullptr,
                                        exePath,
                                        MAX_PATH
                                    );

                                    std::filesystem::path executable(
                                        exePath
                                    );

                                    std::filesystem::path uiPath =
                                        executable.parent_path()
                                        / L"ui"
                                        / L"index.html";

                                    std::wstring url =
                                        L"file:///"
                                        +
                                        uiPath.generic_wstring();

                                    return
                                        g_webView->Navigate(
                                            url.c_str()
                                        );
                                }
                            ).Get()
                        );
                }
            ).Get()
        );

    if (FAILED(hr))
    {
        DestroyWindow(
            g_hWnd
        );

        CoUninitialize();

        return 1;
    }

    // --------------------------------------------------------
    // MESSAGE LOOP
    // --------------------------------------------------------

    MSG msg{};

    while (
        GetMessageW(
            &msg,
            nullptr,
            0,
            0
        ) > 0
    )
    {
        TranslateMessage(
            &msg
        );

        DispatchMessageW(
            &msg
        );
    }

    CoUninitialize();

    return 0;
}
