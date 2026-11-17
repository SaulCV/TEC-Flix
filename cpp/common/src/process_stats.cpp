#include "process_stats.h"

#include <sys/resource.h>

#include <fstream>
#include <sstream>
#include <string>

namespace {
constexpr int64_t kBytesPerKilobyte = 1024;
constexpr double kMicrosecondsPerSecond = 1'000'000.0;
const std::string kMemoryField = "VmRSS:";

double toSeconds(const timeval& time) {
    return static_cast<double>(time.tv_sec) + static_cast<double>(time.tv_usec) / kMicrosecondsPerSecond;
}
}  // namespace

int64_t ProcessStats::residentMemoryBytes() {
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
}

double ProcessStats::cpuTimeSeconds() {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0.0;
    }
    return toSeconds(usage.ru_utime) + toSeconds(usage.ru_stime);
}