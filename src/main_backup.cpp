#include <windows.h>
#include <wrl.h>
#include <WebView2.h>

#include <filesystem>
#include <sstream>
#include <string>
#include <vector>
#include <thread>
#include <memory>
#include <mutex>
#include <chrono>
#include <atomic>

#include "Cleaner.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")

using namespace Microsoft::WRL;

HWND g_hWnd = nullptr;

ComPtr<ICoreWebView2Controller> g_controller;
ComPtr<ICoreWebView2> g_webView;

Cleaner g_cleaner;
std::unique_ptr<Cleaner> g_quickCleaner =
    std::make_unique<Cleaner>();

std::atomic<bool> g_closing{ false };

constexpr UINT WM_APP_SCAN_PROGRESS =
    WM_APP + 1;

constexpr UINT WM_APP_SCAN_DONE =
    WM_APP + 2;

constexpr UINT WM_APP_CLEAN_DONE =
    WM_APP + 3;

constexpr UINT WM_APP_SCAN_CANCELLED =
    WM_APP + 4;

constexpr UINT WM_APP_QUICK_SCAN_PROGRESS =
    WM_APP + 5;

constexpr UINT WM_APP_QUICK_SCAN_DONE =
    WM_APP + 6;

constexpr UINT WM_APP_QUICK_SCAN_CANCELLED =
    WM_APP + 7;


// ============================================================
// HELPERS
// ============================================================

std::wstring GetAppDirectory()
{
    wchar_t buffer[MAX_PATH]{};

    const DWORD length =
        GetModuleFileNameW(
            nullptr,
            buffer,
            MAX_PATH
        );

    if (length == 0)
        return L".";

    std::filesystem::path path(
        std::wstring(buffer, length)
    );

    return path.parent_path().wstring();
}


std::wstring JsonEscape(
    const std::wstring& value)
{
    std::wstring result;

    for (wchar_t c : value)
    {
        switch (c)
        {
        case L'\\':
            result += L"\\\\";
            break;

        case L'"':
            result += L"\\\"";
            break;

        case L'\n':
            result += L"\\n";
            break;

        case L'\r':
            result += L"\\r";
            break;

        case L'\t':
            result += L"\\t";
            break;

        default:
            result += c;
            break;
        }
    }

    return result;
}


std::wstring CategoryToString(
    CleanCategory category)
{
    switch (category)
    {
    case CleanCategory::UserTemp:
        return L"UserTemp";

    case CleanCategory::WindowsTemp:
        return L"WindowsTemp";

    case CleanCategory::Chrome:
        return L"Chrome";

    case CleanCategory::Edge:
        return L"Edge";

    case CleanCategory::Firefox:
        return L"Firefox";

    case CleanCategory::Opera:
        return L"Opera";

    case CleanCategory::OperaGX:
        return L"OperaGX";

    case CleanCategory::Brave:
        return L"Brave";

    case CleanCategory::Vivaldi:
        return L"Vivaldi";

    case CleanCategory::Yandex:
        return L"Yandex";

    case CleanCategory::Arc:
        return L"Arc";

    case CleanCategory::RecycleBin:
        return L"RecycleBin";
    }

    return L"Unknown";
}


bool ParseCategory(
    const std::wstring& value,
    CleanCategory& result)
{
    if (value == L"UserTemp")
    {
        result = CleanCategory::UserTemp;
        return true;
    }

    if (value == L"WindowsTemp")
    {
        result = CleanCategory::WindowsTemp;
        return true;
    }

    if (value == L"Chrome")
    {
        result = CleanCategory::Chrome;
        return true;
    }

    if (value == L"Edge")
    {
        result = CleanCategory::Edge;
        return true;
    }

    if (value == L"Firefox")
    {
        result = CleanCategory::Firefox;
        return true;
    }

    if (value == L"Opera")
    {
        result = CleanCategory::Opera;
        return true;
    }

    if (value == L"OperaGX")
    {
        result = CleanCategory::OperaGX;
        return true;
    }

    if (value == L"Brave")
    {
        result = CleanCategory::Brave;
        return true;
    }

    if (value == L"Vivaldi")
    {
        result = CleanCategory::Vivaldi;
        return true;
    }

    if (value == L"Yandex")
    {
        result = CleanCategory::Yandex;
        return true;
    }

    if (value == L"Arc")
    {
        result = CleanCategory::Arc;
        return true;
    }

    if (value == L"RecycleBin")
    {
        result = CleanCategory::RecycleBin;
        return true;
    }

    return false;
}


// ============================================================
// WEBVIEW MESSAGES
// ============================================================

void SendMessageToWeb(
    const std::wstring& message)
{
    if (g_closing)
        return;

    if (!g_webView)
        return;

    g_webView->PostWebMessageAsString(
        message.c_str()
    );
}


// ============================================================
// JSON
// ============================================================

std::wstring BuildScanJson(
    const std::vector<CategoryResult>& results,
    const std::wstring& type)
{
    std::wstring json =
        L"{\"type\":\"" +
        type +
        L"\",\"categories\":[";

    for (std::size_t i = 0;
         i < results.size();
         ++i)
    {
        const auto& result = results[i];

        if (i > 0)
            json += L",";

        json +=
            L"{\"category\":\"" +
            JsonEscape(
                CategoryToString(
                    result.category
                )
            ) +
            L"\",\"name\":\"" +
            JsonEscape(
                result.name
            ) +
            L"\",\"size\":" +
            std::to_wstring(
                result.size
            ) +
            L",\"files\":" +
            std::to_wstring(
                result.files
            ) +
            L"}";
    }

    json += L"]}";

    return json;
}


std::wstring BuildCleanJson(
    const CleanupResult& result,
    const std::wstring& type)
{
    return
        L"{\"type\":\"" +
        type +
        L"\",\"freed\":" +
        std::to_wstring(
            result.freed
        ) +
        L",\"deleted\":" +
        std::to_wstring(
            result.deleted
        ) +
        L",\"skipped\":" +
        std::to_wstring(
            result.skipped
        ) +
        L"}";
}


// ============================================================
// PROGRESS THROTTLING
// ============================================================

class ProgressLimiter
{
public:
    explicit ProgressLimiter(
        UINT messageId)
        : messageId(messageId)
    {
    }

    void Send(
        int percent,
        const std::wstring& categoryName)
    {
        if (g_closing)
            return;

        const auto now =
            std::chrono::steady_clock::now();

        if (
            percent < 100 &&
            now - lastSend <
                std::chrono::milliseconds(100)
        )
        {
            return;
        }

        lastSend = now;

        auto* data =
            new std::wstring(
                L"\"percent\":" +
                std::to_wstring(percent) +
                L",\"category\":\"" +
                JsonEscape(categoryName) +
                L"\""
            );

        if (
            !PostMessageW(
                g_hWnd,
                messageId,
                0,
                reinterpret_cast<LPARAM>(
                    data
                )
            )
        )
        {
            delete data;
        }
    }

private:
    UINT messageId;

    std::chrono::steady_clock::time_point
        lastSend =
            std::chrono::steady_clock::now() -
            std::chrono::seconds(1);
};


// ============================================================
// DEEP SCAN
// ============================================================

void StartScan(
    const std::vector<CleanCategory>& categories)
{
    SendMessageToWeb(
        L"{\"type\":\"scanStarted\"}"
    );

    std::thread(
        [categories]
        {
            ProgressLimiter limiter(
                WM_APP_SCAN_PROGRESS
            );

            ScanProgressCallback progress =
                [&limiter](
                    int percent,
                    CleanCategory,
                    const std::wstring& categoryName)
                {
                    limiter.Send(
                        percent,
                        categoryName
                    );
                };

            const auto results =
                g_cleaner.Scan(
                    categories,
                    progress
                );

            if (g_closing)
                return;

            if (
                g_cleaner.IsScanCancelled()
            )
            {
                PostMessageW(
                    g_hWnd,
                    WM_APP_SCAN_CANCELLED,
                    0,
                    0
                );

                return;
            }

            auto* result =
                new std::wstring(
                    BuildScanJson(
                        results,
                        L"scanResult"
                    )
                );

            if (
                !PostMessageW(
                    g_hWnd,
                    WM_APP_SCAN_DONE,
                    0,
                    reinterpret_cast<LPARAM>(
                        result
                    )
                )
            )
            {
                delete result;
            }
        }
    ).detach();
}


// ============================================================
// QUICK SCAN
// ============================================================

void StartQuickScan()
{
    SendMessageToWeb(
        L"{\"type\":\"quickScanStarted\"}"
    );

    std::thread(
        []
        {
            ProgressLimiter limiter(
                WM_APP_QUICK_SCAN_PROGRESS
            );

            ScanProgressCallback progress =
                [&limiter](
                    int percent,
                    CleanCategory,
                    const std::wstring& categoryName)
                {
                    limiter.Send(
                        percent,
                        categoryName
                    );
                };

            const auto results =
                g_quickCleaner->QuickScan(
                    progress
                );

            if (g_closing)
                return;

            if (
                g_quickCleaner
                    ->IsScanCancelled()
            )
            {
                PostMessageW(
                    g_hWnd,
                    WM_APP_QUICK_SCAN_CANCELLED,
                    0,
                    0
                );

                return;
            }

            auto* result =
                new std::wstring(
                    BuildScanJson(
                        results,
                        L"quickScanResult"
                    )
                );

            if (
                !PostMessageW(
                    g_hWnd,
                    WM_APP_QUICK_SCAN_DONE,
                    0,
                    reinterpret_cast<LPARAM>(
                        result
                    )
                )
            )
            {
                delete result;
            }
        }
    ).detach();
}


// ============================================================
// DEEP CLEAN
// ============================================================

void StartClean(
    const std::vector<CleanCategory>& categories)
{
    SendMessageToWeb(
        L"{\"type\":\"cleanStarted\"}"
    );

    std::thread(
        [categories]
        {
            const auto result =
                g_cleaner.Clean(
                    categories
                );

            if (g_closing)
                return;

            auto* data =
                new std::wstring(
                    BuildCleanJson(
                        result,
                        L"cleanResult"
                    )
                );

            if (
                !PostMessageW(
                    g_hWnd,
                    WM_APP_CLEAN_DONE,
                    0,
                    reinterpret_cast<LPARAM>(
                        data
                    )
                )
            )
            {
                delete data;
            }
        }
    ).detach();
}


// ============================================================
// WEB MESSAGE PARSING
// ============================================================

std::vector<CleanCategory>
ParseCategories(
    const std::wstring& message)
{
    std::vector<CleanCategory> categories;

    const std::wstring prefix =
        L"scan:";

    if (
        message.rfind(
            prefix,
            0
        ) != 0
    )
    {
        return categories;
    }

    std::wstring list =
        message.substr(
            prefix.length()
        );

    std::size_t start = 0;

    while (start < list.length())
    {
        const std::size_t comma =
            list.find(
                L',',
                start
            );

        const std::wstring value =
            list.substr(
                start,
                comma == std::wstring::npos
                    ? std::wstring::npos
                    : comma - start
            );

        CleanCategory category;

        if (
            ParseCategory(
                value,
                category
            )
        )
        {
            categories.push_back(
                category
            );
        }

        if (
            comma == std::wstring::npos
        )
        {
            break;
        }

        start = comma + 1;
    }

    return categories;
}


std::vector<CleanCategory>
ParseCleanCategories(
    const std::wstring& message)
{
    const std::wstring prefix =
        L"clean:";

    std::vector<CleanCategory> categories;

    if (
        message.rfind(
            prefix,
            0
        ) != 0
    )
    {
        return categories;
    }

    std::wstring list =
        message.substr(
            prefix.length()
        );

    std::size_t start = 0;

    while (start < list.length())
    {
        const std::size_t comma =
            list.find(
                L',',
                start
            );

        const std::wstring value =
            list.substr(
                start,
                comma == std::wstring::npos
                    ? std::wstring::npos
                    : comma - start
            );

        CleanCategory category;

        if (
            ParseCategory(
                value,
                category
            )
        )
        {
            categories.push_back(
                category
            );
        }

        if (
            comma == std::wstring::npos
        )
        {
            break;
        }

        start = comma + 1;
    }

    return categories;
}


// ============================================================
// WEB MESSAGE HANDLER
// ============================================================

void HandleWebMessage(
    const std::wstring& message)
{
    if (g_closing)
        return;

    if (message == L"quickScan")
    {
        StartQuickScan();
        return;
    }

    if (message == L"quickClean")
    {
        SendMessageToWeb(
            L"{\"type\":\"quickCleanStarted\"}"
        );

        std::thread(
            []
            {
                const auto result =
                    g_quickCleaner->QuickClean();

                if (g_closing)
                    return;

                auto* data =
                    new std::wstring(
                        BuildCleanJson(
                            result,
                            L"quickCleanResult"
                        )
                    );

                if (
                    !PostMessageW(
                        g_hWnd,
                        WM_APP_CLEAN_DONE,
                        0,
                        reinterpret_cast<LPARAM>(
                            data
                        )
                    )
                )
                {
                    delete data;
                }
            }
        ).detach();

        return;
    }

    if (message == L"cancelScan")
    {
        g_cleaner.CancelScan();
        return;
    }

    if (message == L"cancelQuickScan")
    {
        g_quickCleaner->CancelScan();
        return;
    }

    if (
        message.rfind(
            L"scan:",
            0
        ) == 0
    )
    {
        const auto categories =
            ParseCategories(
                message
            );

        if (categories.empty())
        {
            SendMessageToWeb(
                L"{\"type\":\"error\",\"message\":\"Не выбраны категории\"}"
            );

            return;
        }

        StartScan(categories);
        return;
    }

    if (
        message.rfind(
            L"clean:",
            0
        ) == 0
    )
    {
        const auto categories =
            ParseCleanCategories(
                message
            );

        if (categories.empty())
        {
            SendMessageToWeb(
                L"{\"type\":\"error\",\"message\":\"Не выбраны категории\"}"
            );

            return;
        }

        StartClean(categories);
        return;
    }
}


// ============================================================
// WINDOW PROCEDURE
// ============================================================

LRESULT CALLBACK WindowProc(
    HWND hwnd,
    UINT message,
    WPARAM,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_APP_QUICK_SCAN_PROGRESS:
    {
        auto* data =
            reinterpret_cast<std::wstring*>(
                lParam
            );

        if (data)
        {
            SendMessageToWeb(
                L"{\"type\":\"quickScanProgress\"," +
                *data +
                L"}"
            );

            delete data;
        }

        return 0;
    }


    case WM_APP_QUICK_SCAN_CANCELLED:
    {
        SendMessageToWeb(
            L"{\"type\":\"quickScanCancelled\"}"
        );

        return 0;
    }


    case WM_APP_QUICK_SCAN_DONE:
    {
        auto* data =
            reinterpret_cast<std::wstring*>(
                lParam
            );

        if (data)
        {
            SendMessageToWeb(*data);
            delete data;
        }

        return 0;
    }


    case WM_APP_SCAN_PROGRESS:
    {
        auto* data =
            reinterpret_cast<std::wstring*>(
                lParam
            );

        if (data)
        {
            SendMessageToWeb(
                L"{\"type\":\"scanProgress\"," +
                *data +
                L"}"
            );

            delete data;
        }

        return 0;
    }


    case WM_APP_SCAN_CANCELLED:
    {
        SendMessageToWeb(
            L"{\"type\":\"scanCancelled\"}"
        );

        return 0;
    }


    case WM_APP_SCAN_DONE:
    {
        auto* data =
            reinterpret_cast<std::wstring*>(
                lParam
            );

        if (data)
        {
            SendMessageToWeb(*data);
            delete data;
        }

        return 0;
    }


    case WM_APP_CLEAN_DONE:
    {
        auto* data =
            reinterpret_cast<std::wstring*>(
                lParam
            );

        if (data)
        {
            SendMessageToWeb(*data);
            delete data;
        }

        return 0;
    }


    case WM_SIZE:
    {
        if (g_controller)
        {
            RECT bounds{};

            GetClientRect(
                hwnd,
                &bounds
            );

            g_controller->put_Bounds(
                bounds
            );
        }

        return 0;
    }


    case WM_CLOSE:
    {
        if (g_closing)
            return 0;

        g_closing = true;

        g_cleaner.CancelScan();

        if (g_quickCleaner)
            g_quickCleaner->CancelScan();

        DestroyWindow(hwnd);

        return 0;
    }


    case WM_DESTROY:
    {
        g_closing = true;

        g_webView.Reset();
        g_controller.Reset();

        PostQuitMessage(0);

        return 0;
    }
    }

    return DefWindowProcW(
        hwnd,
        message,
        0,
        lParam
    );
}


// ============================================================
// ENTRY
// ============================================================

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE,
    PWSTR,
    int nCmdShow)
{
    const HRESULT initResult =
        CoInitializeEx(
            nullptr,
            COINIT_APARTMENTTHREADED
        );

    if (FAILED(initResult))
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

    RegisterClassW(&wc);

    g_hWnd =
        CreateWindowExW(
            0,
            CLASS_NAME,
            L"PC Cleaner",
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            1250,
            820,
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

    UpdateWindow(g_hWnd);


    HRESULT hr =
        CreateCoreWebView2EnvironmentWithOptions(
            nullptr,
            nullptr,
            nullptr,

            Callback<
                ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler
            >(
                [](HRESULT result,
                   ICoreWebView2Environment* environment)
                {
                    if (
                        FAILED(result) ||
                        !environment
                    )
                    {
                        return E_FAIL;
                    }

                    return environment
                        ->CreateCoreWebView2Controller(
                            g_hWnd,

                            Callback<
                                ICoreWebView2CreateCoreWebView2ControllerCompletedHandler
                            >(
                                [](HRESULT result,
                                   ICoreWebView2Controller* controller)
                                {
                                    if (
                                        FAILED(result) ||
                                        !controller
                                    )
                                    {
                                        return E_FAIL;
                                    }

                                    g_controller =
                                        controller;

                                    HRESULT hr =
                                        controller
                                        ->get_CoreWebView2(
                                            &g_webView
                                        );

                                    if (FAILED(hr))
                                        return hr;

                                    RECT bounds{};

                                    GetClientRect(
                                        g_hWnd,
                                        &bounds
                                    );

                                    g_controller
                                        ->put_Bounds(
                                            bounds
                                        );

                                    g_webView
                                        ->add_WebMessageReceived(
                                            Callback<
                                                ICoreWebView2WebMessageReceivedEventHandler
                                            >(
                                                [](ICoreWebView2*,
                                                   ICoreWebView2WebMessageReceivedEventArgs* args)
                                                {
                                                    if (g_closing)
                                                        return S_OK;

                                                    LPWSTR message =
                                                        nullptr;

                                                    const HRESULT hr =
                                                        args
                                                        ->TryGetWebMessageAsString(
                                                            &message
                                                        );

                                                    if (
                                                        SUCCEEDED(hr) &&
                                                        message
                                                    )
                                                    {
                                                        HandleWebMessage(
                                                            message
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

                                    std::wstring htmlPath =
                                        L"file:///" +
                                        GetAppDirectory() +
                                        L"/ui/index.html";

                                    for (
                                        wchar_t& c :
                                        htmlPath)
                                    {
                                        if (c == L'\\')
                                            c = L'/';
                                    }

                                    return g_webView
                                        ->Navigate(
                                            htmlPath.c_str()
                                        );
                                }
                            ).Get()
                        );
                }
            ).Get()
        );

    if (FAILED(hr))
    {
        DestroyWindow(g_hWnd);
        CoUninitialize();
        return 1;
    }


    MSG msg{};

    while (
        GetMessageW(
            &msg,
            nullptr,
            0,
            0))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }


    g_closing = true;

    g_cleaner.CancelScan();

    if (g_quickCleaner)
        g_quickCleaner->CancelScan();

    g_webView.Reset();
    g_controller.Reset();

    CoUninitialize();

    return 0;
}
