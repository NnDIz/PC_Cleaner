#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <cstdint>
#include <functional>
#include <atomic>
#include <mutex>

enum class CleanCategory
{
    UserTemp = 0,
    WindowsTemp = 1,
    Chrome = 2,
    Edge = 3,
    Firefox = 4,
    Opera = 5,
    OperaGX = 6,
    Brave = 7,
    Vivaldi = 8,
    Yandex = 9,
    Arc = 10,
    RecycleBin = 11,
    Downloads = 12
};

struct CategoryResult
{
    CleanCategory category;
    std::wstring name;

    std::uintmax_t size = 0;
    std::uint64_t files = 0;

    std::vector<std::filesystem::path> filesToDelete;
};

struct CleanupResult
{
    std::uintmax_t freed = 0;
    std::uint64_t deleted = 0;
    std::uint64_t skipped = 0;
    std::vector<std::filesystem::path> deletedPaths;
};

using CleanProgressCallback = std::function<void(
    int percent,
    CleanCategory category,
    const std::wstring& categoryName,
    std::uint64_t processed,
    std::uint64_t total
)>;

using ScanProgressCallback =
    std::function<void(
        int percent,
        CleanCategory category,
        const std::wstring& categoryName
    )>;

class Cleaner
{
public:
    std::vector<CategoryResult> Scan(
        const std::vector<CleanCategory>& categories,
        const ScanProgressCallback& progress = {}
    );

    std::vector<CategoryResult> QuickScan(
        const ScanProgressCallback& progress = {}
    );

    CleanupResult Clean(
        const std::vector<CleanCategory>& categories,
        const CleanProgressCallback& progress = {}
    );

    CleanupResult QuickClean(const CleanProgressCallback& progress = {});

    void PrepareScan();
    void CancelScan();

    bool IsScanCancelled() const;

private:
    CategoryResult ScanFolder(
        CleanCategory category,
        const std::wstring& name,
        const std::filesystem::path& folder,
        const ScanProgressCallback& progress,
        int progressStart,
        int progressEnd
    );

    void ScanBrowser(
        std::vector<CategoryResult>& results,
        CleanCategory category,
        const std::wstring& name,
        const std::filesystem::path& root,
        const ScanProgressCallback& progress,
        int progressStart,
        int progressEnd
    );

    void ScanFirefox(
        std::vector<CategoryResult>& results,
        const ScanProgressCallback& progress,
        int progressStart,
        int progressEnd
    );

    std::vector<CategoryResult> lastResults;

    std::mutex operationMutex;
    std::atomic<bool> scanCancelled{ false };
    std::atomic<bool> scanCompleted{ false };
    std::atomic<bool> cleaningInProgress{ false };
};
