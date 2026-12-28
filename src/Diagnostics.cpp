#include "Diagnostics.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
std::uint64_t FileTimeValue(const FILETIME& value)
{
    ULARGE_INTEGER number{};
    number.LowPart = value.dwLowDateTime;
    number.HighPart = value.dwHighDateTime;
    return number.QuadPart;
}

struct CpuTimes
{
    std::uint64_t idle = 0;
    std::uint64_t kernel = 0;
    std::uint64_t user = 0;
};

bool ReadCpuTimes(CpuTimes& value)
{
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user))
        return false;
    value = {FileTimeValue(idle), FileTimeValue(kernel), FileTimeValue(user)};
    return true;
}

struct ProcessTimes
{
    std::uint64_t total = 0;
    std::wstring name;
};

std::map<DWORD, ProcessTimes> ReadProcesses()
{
    std::map<DWORD, ProcessTimes> result;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return result;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry))
    {
        do
        {
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (process)
            {
                FILETIME created{}, exited{}, kernel{}, user{};
                if (GetProcessTimes(process, &created, &exited, &kernel, &user))
                {
                    result[entry.th32ProcessID] = {
                        FileTimeValue(kernel) + FileTimeValue(user),
                        entry.szExeFile
                    };
                }
                CloseHandle(process);
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return result;
}

std::string EscapeJson(const std::wstring& value)
{
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), utf8.data(), size, nullptr, nullptr);
    std::string out;
    for (char ch : utf8)
    {
        if (ch == '"' || ch == '\\') { out += '\\'; out += ch; }
        else if (static_cast<unsigned char>(ch) < 32) out += ' ';
        else out += ch;
    }
    return out;
}

double Percent(std::uint64_t part, std::uint64_t whole)
{
    return whole ? std::max(0.0, std::min(100.0, 100.0 * static_cast<double>(part) / whole)) : 0.0;
}
}

std::string RunSystemDiagnostics()
{
    CpuTimes cpuBefore{}, cpuAfter{};

    // Keep the process sampling window inside the system CPU sampling window.
    // This avoids counting process enumeration time outside the denominator.
    if (!ReadCpuTimes(cpuBefore))
        return R"({"type":"diagnosticsError","message":"Windows не предоставила счётчики загрузки процессора."})";

    const auto processesBefore = ReadProcesses();
    Sleep(1100);
    const auto processesAfter = ReadProcesses();

    if (!ReadCpuTimes(cpuAfter))
        return R"({"type":"diagnosticsError","message":"Не удалось получить повторные счётчики процессора."})";
    const auto elapsed = (cpuAfter.kernel - cpuBefore.kernel) + (cpuAfter.user - cpuBefore.user);
    const auto idle = cpuAfter.idle - cpuBefore.idle;
    const double cpuUsage = elapsed > idle ? Percent(elapsed - idle, elapsed) : 0.0;

    SYSTEM_INFO systemInfo{};
    GetSystemInfo(&systemInfo);
    const DWORD logicalCpus = std::max<DWORD>(1, systemInfo.dwNumberOfProcessors);

    struct HotProcess { DWORD pid; std::wstring name; double cpu; };
    std::vector<HotProcess> hot;
    double visibleProcessCpu = 0.0;
    for (const auto& item : processesAfter)
    {
        const auto previous = processesBefore.find(item.first);
        if (previous == processesBefore.end() || item.second.total < previous->second.total)
            continue;
        const double usage = elapsed > 0
            ? 100.0 * static_cast<double>(item.second.total - previous->second.total) / static_cast<double>(elapsed)
            : 0.0;
        if (usage > 0.1)
        {
            hot.push_back({item.first, item.second.name, usage});
            visibleProcessCpu += usage;
        }
    }

    std::sort(hot.begin(), hot.end(), [](const HotProcess& a, const HotProcess& b) { return a.cpu > b.cpu; });
    if (hot.size() > 12) hot.resize(12);

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    const bool memoryOk = GlobalMemoryStatusEx(&memory) != FALSE;

    wchar_t windowsDirectory[MAX_PATH]{};
    const UINT windowsLength = GetWindowsDirectoryW(windowsDirectory, MAX_PATH);
    std::wstring systemDrive = windowsLength >= 3 && windowsLength < MAX_PATH
        ? std::wstring(windowsDirectory, 3)
        : L"C:\\";
    ULARGE_INTEGER available{}, total{}, free{};
    const bool diskOk = GetDiskFreeSpaceExW(systemDrive.c_str(), &available, &total, &free) != FALSE;

    const double unattributed = std::max(0.0, cpuUsage - visibleProcessCpu);
    const bool hiddenLoad = cpuUsage >= 80.0 && visibleProcessCpu < cpuUsage * 0.55;

    std::ostringstream json;
    json << std::fixed << std::setprecision(1);
    json << "{\"type\":\"diagnosticsResult\","
         << "\"cpu\":" << cpuUsage << ","
         << "\"memoryAvailable\":" << (memoryOk ? "true" : "false") << ","
         << "\"memory\":" << (memoryOk ? memory.dwMemoryLoad : 0) << ","
         << "\"memoryUsed\":" << (memoryOk ? memory.ullTotalPhys - memory.ullAvailPhys : 0) << ","
         << "\"memoryTotal\":" << (memoryOk ? memory.ullTotalPhys : 0) << ","
         << "\"diskAvailable\":" << (diskOk ? "true" : "false") << ","
         << "\"diskDrive\":\"" << (systemDrive.size() >= 2 ? std::string(1, static_cast<char>(systemDrive[0])) : "C") << ":\","
         << "\"diskUsed\":" << (diskOk ? total.QuadPart - free.QuadPart : 0) << ","
         << "\"diskTotal\":" << (diskOk ? total.QuadPart : 0) << ","
         << "\"unattributedCpu\":" << unattributed << ","
         << "\"hiddenLoad\":" << (hiddenLoad ? "true" : "false") << ","
         << "\"logicalCpus\":" << logicalCpus << ","
         << "\"processes\":[";
    for (std::size_t i = 0; i < hot.size(); ++i)
    {
        if (i) json << ",";
        json << "{\"pid\":" << hot[i].pid
             << ",\"name\":\"" << EscapeJson(hot[i].name)
             << "\",\"cpu\":" << hot[i].cpu << "}";
    }
    json << "],\"note\":\"Значения CPU рассчитаны по двум системным снимкам. Нагрузка, не сопоставленная видимым процессам, может относиться к ядру Windows, драйверам, прерываниям или процессам с ограниченным доступом; это направление проверки, а не доказательство неисправности.\"}";
    return json.str();
}
