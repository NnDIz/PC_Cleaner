#include "UpdateManager.h"

#include <windows.h>
#include <winhttp.h>

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <utility>

#pragma comment(lib, "winhttp.lib")

namespace fs = std::filesystem;

namespace
{
    constexpr wchar_t kApiHost[] = L"api.github.com";
    constexpr wchar_t kReleasePath[] = L"/repos/NnDIz/PC_Cleaner/releases/latest";
    constexpr char kReleaseAssetPrefix[] =
        "https://github.com/NnDIz/PC_Cleaner/releases/download/";

    std::wstring Wide(const std::string& value)
    {
        if (value.empty())
            return {};

        const int length = MultiByteToWideChar(
            CP_UTF8, 0, value.data(),
            static_cast<int>(value.size()), nullptr, 0
        );

        if (length <= 0)
            return {};

        std::wstring result(length, L'\0');
        MultiByteToWideChar(
            CP_UTF8, 0, value.data(),
            static_cast<int>(value.size()), result.data(), length
        );
        return result;
    }

    std::string EscapeJson(const std::string& value)
    {
        std::string result;
        result.reserve(value.size());

        for (const char ch : value)
        {
            switch (ch)
            {
            case '"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\n': result += "\\n"; break;
            case '\r': break;
            case '\t': result += "\\t"; break;
            default: result += ch; break;
            }
        }

        return result;
    }

    std::string JsonString(const std::string& json, const std::string& key)
    {
        const std::regex pattern(
            "\"" + key + "\"\\s*:\\s*\"((?:\\\\.|[^\"])*)\""
        );

        std::smatch match;
        return std::regex_search(json, match, pattern)
            ? match[1].str()
            : std::string{};
    }

    bool IsNewer(std::string candidate, std::string current)
    {
        if (!candidate.empty() && (candidate[0] == 'v' || candidate[0] == 'V'))
            candidate.erase(0, 1);
        if (!current.empty() && (current[0] == 'v' || current[0] == 'V'))
            current.erase(0, 1);

        std::stringstream left(candidate);
        std::stringstream right(current);

        for (int part = 0; part < 3; ++part)
        {
            std::string a;
            std::string b;
            int versionA = 0;
            int versionB = 0;

            if (std::getline(left, a, '.'))
            {
                try { versionA = std::stoi(a); }
                catch (...) { return false; }
            }

            if (std::getline(right, b, '.'))
            {
                try { versionB = std::stoi(b); }
                catch (...) { return false; }
            }

            if (versionA != versionB)
                return versionA > versionB;
        }

        return false;
    }

    bool IsAllowedReleaseAssetUrl(const std::string& url, const char* suffix)
    {
        if (url.rfind(kReleaseAssetPrefix, 0) != 0)
            return false;

        const std::string relative = url.substr(sizeof(kReleaseAssetPrefix) - 1);
        const std::string ending(suffix);
        const size_t separator = relative.find('/');

        if (separator == std::string::npos ||
            separator == 0 ||
            relative.find('/', separator + 1) != std::string::npos ||
            relative.substr(separator + 1) != ending)
            return false;

        const std::string tag = relative.substr(0, separator);
        if (tag == "." || tag == "..")
            return false;

        for (const unsigned char ch : tag)
        {
            if (!std::isalnum(ch) && ch != '.' && ch != '_' && ch != '-')
                return false;
        }

        return true;
    }

    bool FindReleaseAsset(
        const std::string& json,
        const std::string& ending,
        std::string& url)
    {
        const std::regex pattern(
            "\"browser_download_url\"\\s*:\\s*\"(https://github\\.com/NnDIz/PC_Cleaner/releases/download/[^\"]+)\""
        );

        for (std::sregex_iterator it(json.begin(), json.end(), pattern), end;
             it != end; ++it)
        {
            const std::string candidate = (*it)[1].str();
            if (candidate.size() >= ending.size() &&
                candidate.compare(candidate.size() - ending.size(), ending.size(), ending) == 0 &&
                IsAllowedReleaseAssetUrl(candidate, ending.c_str()))
            {
                url = candidate;
                return true;
            }
        }

        return false;
    }

    HINTERNET OpenSession()
    {
        HINTERNET session = WinHttpOpen(
            L"PC-Cleaner-Updater/1.1",
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0
        );

        if (session)
            WinHttpSetTimeouts(session, 15000, 15000, 30000, 30000);

        return session;
    }

    bool ReadHttpResponse(
        HINTERNET request,
        std::string& output,
        std::uint64_t maximumBytes)
    {
        if (!WinHttpReceiveResponse(request, nullptr))
            return false;

        DWORD status = 0;
        DWORD statusSize = sizeof(status);

        if (!WinHttpQueryHeaders(
            request,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX) ||
            status != 200)
            return false;

        std::uint64_t total = 0;

        for (;;)
        {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available))
                return false;

            if (available == 0)
                break;

            total += available;
            if (total > maximumBytes)
                return false;

            std::string chunk(available, '\0');
            DWORD received = 0;

            if (!WinHttpReadData(
                request, chunk.data(), available, &received))
                return false;

            chunk.resize(received);
            output += chunk;
        }

        return true;
    }

    bool GetLatestRelease(std::string& json)
    {
        HINTERNET session = OpenSession();
        if (!session)
            return false;

        HINTERNET connection = WinHttpConnect(
            session, kApiHost, INTERNET_DEFAULT_HTTPS_PORT, 0
        );

        HINTERNET request = connection
            ? WinHttpOpenRequest(
                connection,
                L"GET",
                kReleasePath,
                nullptr,
                WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE)
            : nullptr;

        bool success = false;

        if (request &&
            WinHttpSendRequest(
                request,
                WINHTTP_NO_ADDITIONAL_HEADERS,
                0,
                WINHTTP_NO_REQUEST_DATA,
                0,
                0,
                0))
        {
            success = ReadHttpResponse(request, json, 4 * 1024 * 1024);
        }

        if (request) WinHttpCloseHandle(request);
        if (connection) WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);

        return success;
    }

    bool DownloadToFile(
        const std::string& url,
        const fs::path& destination,
        std::uint64_t maximumBytes)
    {
        if (url.rfind(kReleaseAssetPrefix, 0) != 0 ||
            url.find("..") != std::string::npos ||
            url.find('\\') != std::string::npos ||
            url.find('?') != std::string::npos ||
            url.find('#') != std::string::npos)
            return false;

        const std::string relative = url.substr(
            std::string("https://github.com").size()
        );
        const std::wstring requestPath = Wide(relative);

        HINTERNET session = OpenSession();
        if (!session)
            return false;

        HINTERNET connection = WinHttpConnect(
            session, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0
        );

        HINTERNET request = connection
            ? WinHttpOpenRequest(
                connection,
                L"GET",
                requestPath.c_str(),
                nullptr,
                WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE)
            : nullptr;

        bool success = false;

        if (request &&
            WinHttpSendRequest(
                request,
                WINHTTP_NO_ADDITIONAL_HEADERS,
                0,
                WINHTTP_NO_REQUEST_DATA,
                0,
                0,
                0) &&
            WinHttpReceiveResponse(request, nullptr))
        {
            DWORD status = 0;
            DWORD statusSize = sizeof(status);

            if (WinHttpQueryHeaders(
                request,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &status,
                &statusSize,
                WINHTTP_NO_HEADER_INDEX) &&
                status == 200)
            {
                std::ofstream file(destination, std::ios::binary | std::ios::trunc);
                if (file)
                {
                    std::uint64_t total = 0;
                    success = true;

                    for (;;)
                    {
                        DWORD available = 0;
                        if (!WinHttpQueryDataAvailable(request, &available))
                        {
                            success = false;
                            break;
                        }

                        if (available == 0)
                            break;

                        total += available;
                        if (total > maximumBytes)
                        {
                            success = false;
                            break;
                        }

                        std::vector<char> buffer(available);
                        DWORD received = 0;

                        if (!WinHttpReadData(
                            request, buffer.data(), available, &received))
                        {
                            success = false;
                            break;
                        }

                        file.write(buffer.data(), received);
                        if (!file)
                        {
                            success = false;
                            break;
                        }
                    }

                    file.flush();
                    if (!file)
                        success = false;
                }
            }
        }

        if (request) WinHttpCloseHandle(request);
        if (connection) WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);

        if (!success)
        {
            std::error_code ec;
            fs::remove(destination, ec);
        }

        return success;
    }

    std::wstring PowerShellQuote(const fs::path& path)
    {
        std::wstring value = path.wstring();
        std::wstring escaped;

        for (const wchar_t ch : value)
        {
            escaped += ch;
            if (ch == L'\'')
                escaped += L'\'';
        }

        return L"'" + escaped + L"'";
    }

    bool WriteInstallerScript(
        const fs::path& script,
        const fs::path& zip,
        const fs::path& checksum,
        const fs::path& workDirectory,
        const fs::path& installDirectory,
        const fs::path& executable,
        DWORD processId)
    {
        std::wostringstream scriptText;

        const auto qZip = PowerShellQuote(zip);
        const auto qChecksum = PowerShellQuote(checksum);
        const auto qWork = PowerShellQuote(workDirectory);
        const auto qInstall = PowerShellQuote(installDirectory);
        const auto qExecutable = PowerShellQuote(executable);

        scriptText
            << L"$ErrorActionPreference = 'Stop'\n"
            << L"$zip = " << qZip << L"\n"
            << L"$checksumFile = " << qChecksum << L"\n"
            << L"$work = " << qWork << L"\n"
            << L"$install = " << qInstall << L"\n"
            << L"$exe = " << qExecutable << L"\n"
            << L"$stage = Join-Path $work 'stage'\n"
            << L"$backup = Join-Path $work 'backup'\n"
            << L"$hadInstall = $false\n"
            << L"try {\n"
            << L"  if (Get-Process -Id " << processId << L" -ErrorAction SilentlyContinue) { Wait-Process -Id " << processId << L" -Timeout 180; if (Get-Process -Id " << processId << L" -ErrorAction SilentlyContinue) { throw 'Application did not close in time.' } }\n"
            << L"  $expected = (Get-Content -LiteralPath $checksumFile -Raw).Trim().ToLowerInvariant()\n"
            << L"  if ($expected -notmatch '^[a-f0-9]{64}$') { throw 'Invalid SHA-256 checksum file.' }\n"
            << L"  $actual = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()\n"
            << L"  if ($actual -ne $expected) { throw 'Update package SHA-256 verification failed.' }\n"
            << L"  New-Item -ItemType Directory -Force -Path $stage | Out-Null\n"
            << L"  Expand-Archive -LiteralPath $zip -DestinationPath $stage -Force\n"
            << L"  if (!(Test-Path -LiteralPath (Join-Path $stage 'PC_Cleaner.exe')) -or "
            << L"!(Test-Path -LiteralPath (Join-Path $stage 'WebView2Loader.dll')) -or "
            << L"!(Test-Path -LiteralPath (Join-Path $stage 'ui/index.html'))) { throw 'Update archive layout is invalid.' }\n"
            << L"  $hadInstall = Test-Path -LiteralPath $install\n"
            << L"  if ($hadInstall) {\n"
            << L"    New-Item -ItemType Directory -Force -Path $backup | Out-Null\n"
            << L"    Get-ChildItem -LiteralPath $install -Force | Copy-Item -Destination $backup -Recurse -Force\n"
            << L"  } else {\n"
            << L"    New-Item -ItemType Directory -Force -Path $install | Out-Null\n"
            << L"  }\n"
            << L"  try {\n"
            << L"    Get-ChildItem -LiteralPath $install -Force | Remove-Item -Recurse -Force\n"
            << L"    Get-ChildItem -LiteralPath $stage -Force | Copy-Item -Destination $install -Recurse -Force\n"
            << L"    if (!(Test-Path -LiteralPath $exe) -or !(Test-Path -LiteralPath (Join-Path $install 'ui/index.html'))) { throw 'Installed files are incomplete.' }\n"
            << L"    $newProcess = Start-Process -FilePath $exe -WorkingDirectory $install -PassThru\n"
            << L"    Start-Sleep -Seconds 2\n"
            << L"    if ($newProcess.HasExited) { throw 'Updated application exited during startup.' }\n"
            << L"  } catch {\n"
            << L"    Get-ChildItem -LiteralPath $install -Force -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue\n"
            << L"    if ($hadInstall) {\n"
            << L"      Get-ChildItem -LiteralPath $backup -Force | Copy-Item -Destination $install -Recurse -Force\n"
            << L"      if (Test-Path -LiteralPath $exe) { Start-Process -FilePath $exe -WorkingDirectory $install }\n"
            << L"    }\n"
            << L"    throw\n"
            << L"  }\n"
            << L"  Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue\n"
            << L"} catch {\n"
            << L"  $log = Join-Path $env:TEMP 'PC-Cleaner-update-error.log'\n"
            << L"  Set-Content -LiteralPath $log -Value $_.Exception.Message\n"
            << L"  exit 1\n"
            << L"}\n";

        const std::wstring contents = scriptText.str();
        std::ofstream output(script, std::ios::binary | std::ios::trunc);
        if (!output)
            return false;

        // PowerShell reliably reads UTF-16LE scripts, including Cyrillic paths.
        const unsigned char bom[] = { 0xFF, 0xFE };
        output.write(reinterpret_cast<const char*>(bom), sizeof(bom));
        output.write(
            reinterpret_cast<const char*>(contents.data()),
            static_cast<std::streamsize>(contents.size() * sizeof(wchar_t))
        );
        output.close();
        return static_cast<bool>(output);
    }
}

std::string CheckForUpdatesJson()
{
    std::string json;

    if (!GetLatestRelease(json))
    {
        return R"({"type":"updateCheckError","message":"Не удалось связаться с GitHub. Проверьте интернет."})";
    }

    const std::string tag = JsonString(json, "tag_name");
    const std::string notes = JsonString(json, "body");
    const std::string page = JsonString(json, "html_url");

    if (tag.empty())
    {
        return R"({"type":"updateCheckError","message":"Не удалось определить версию релиза."})";
    }

    if (!IsNewer(tag, PC_CLEANER_VERSION))
    {
        return "{\"type\":\"updateUpToDate\",\"version\":\"" +
            EscapeJson(PC_CLEANER_VERSION) + "\"}";
    }

    std::string packageUrl;
    std::string checksumUrl;

    if (!FindReleaseAsset(json, "PC-Cleaner-win-x64.zip", packageUrl) ||
        !FindReleaseAsset(json, "PC-Cleaner-win-x64.zip.sha256", checksumUrl))
    {
        return R"({"type":"updateCheckError","message":"В релизе отсутствует пакет или его SHA-256 контрольная сумма."})";
    }

    return "{\"type\":\"updateAvailable\",\"version\":\"" +
        EscapeJson(tag) +
        "\",\"notes\":\"" + EscapeJson(notes) +
        "\",\"url\":\"" + EscapeJson(packageUrl) +
        "\",\"checksumUrl\":\"" + EscapeJson(checksumUrl) +
        "\",\"releaseUrl\":\"" + EscapeJson(page) + "\"}";
}

bool DownloadAndInstallUpdate(
    const std::string& downloadUrl,
    const std::string& checksumUrl,
    HWND window)
{
    if (!IsWindow(window) ||
        !IsAllowedReleaseAssetUrl(downloadUrl, "PC-Cleaner-win-x64.zip") ||
        !IsAllowedReleaseAssetUrl(checksumUrl, "PC-Cleaner-win-x64.zip.sha256"))
        return false;

    wchar_t tempPath[MAX_PATH]{};
    wchar_t executablePath[MAX_PATH]{};
    wchar_t uniquePath[MAX_PATH]{};

    if (!GetTempPathW(MAX_PATH, tempPath) ||
        !GetModuleFileNameW(nullptr, executablePath, MAX_PATH) ||
        !GetTempFileNameW(tempPath, L"pcc", 0, uniquePath))
        return false;

    const fs::path workDirectory(uniquePath);
    const fs::path executable(executablePath);
    const fs::path installDirectory = executable.parent_path();

    std::error_code ec;
    fs::remove(workDirectory, ec);
    ec.clear();

    if (!fs::create_directory(workDirectory, ec) || ec)
        return false;

    const fs::path zip = workDirectory / L"PC-Cleaner-win-x64.zip";
    const fs::path checksum = workDirectory / L"PC-Cleaner-win-x64.zip.sha256";
    const fs::path script = workDirectory / L"install-update.ps1";

    if (!DownloadToFile(downloadUrl, zip, 1024ull * 1024ull * 1024ull) ||
        !DownloadToFile(checksumUrl, checksum, 4096))
    {
        fs::remove_all(workDirectory, ec);
        return false;
    }

    if (!WriteInstallerScript(
        script,
        zip,
        checksum,
        workDirectory,
        installDirectory,
        executable,
        GetCurrentProcessId()))
    {
        fs::remove_all(workDirectory, ec);
        return false;
    }

    std::wstring command =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass "
        L"-WindowStyle Hidden -File \"" + script.wstring() + L"\"";

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};

    if (!CreateProcessW(
        nullptr,
        command.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startup,
        &process))
    {
        fs::remove_all(workDirectory, ec);
        return false;
    }

    CloseHandle(process.hThread);

    if (!PostMessageW(window, WM_CLOSE, 0, 0))
    {
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hProcess);
        fs::remove_all(workDirectory, ec);
        return false;
    }

    CloseHandle(process.hProcess);
    return true;
}
