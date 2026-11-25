#include "process_stats.h"

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>

#include <fstream>
#include <sstream>
#include <string>
#endif

#if !defined(_WIN32)
namespace {
constexpr int64_t kBytesPerKilobyte = 1024;
constexpr double kMicrosecondsPerSecond = 1'000'000.0;
const std::string kMemoryField = "VmRSS:";

double toSeconds(const timeval& time) {
    return static_cast<double>(time.tv_sec) + static_cast<double>(time.tv_usec) / kMicrosecondsPerSecond;
}
}  // namespace
#endif

int64_t ProcessStats::residentMemoryBytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX memoryCounters{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
                              reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memoryCounters),
                              sizeof(memoryCounters))) {
        return 0;
    }
    return static_cast<int64_t>(memoryCounters.WorkingSetSize);
#else
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.rfind(kMemoryField, 0) == 0) {
            std::istringstream fields(line.substr(kMemoryField.size()));
            int64_t kilobytes = 0;
            fields >> kilobytes;
            return kilobytes * kBytesPerKilobyte;
        }
    }
    return 0;
#endif
}

double ProcessStats::cpuTimeSeconds() {
#if defined(_WIN32)
    FILETIME creationTime{};
    FILETIME exitTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    if (!GetProcessTimes(GetCurrentProcess(), &creationTime, &exitTime, &kernelTime, &userTime)) {
        return 0.0;
    }

    const ULONGLONG kernelTicks = (static_cast<ULONGLONG>(kernelTime.dwHighDateTime) << 32) |
                                  kernelTime.dwLowDateTime;
    const ULONGLONG userTicks = (static_cast<ULONGLONG>(userTime.dwHighDateTime) << 32) |
                                userTime.dwLowDateTime;
    constexpr double kFileTimeTicksPerSecond = 10'000'000.0;
    return static_cast<double>(kernelTicks + userTicks) / kFileTimeTicksPerSecond;
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0.0;
    }
    return toSeconds(usage.ru_utime) + toSeconds(usage.ru_stime);
#endif
}