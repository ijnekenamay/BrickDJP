#include "core/MemoryBudget.h"

#include <cstdio>
#include <cstring>

namespace brickdjp {

MemoryStatus readMemoryStatus() {
    MemoryStatus status;
    std::FILE* file = std::fopen("/proc/self/status", "r");
    if (!file) return status;
    char line[256];
    while (std::fgets(line, sizeof(line), file)) {
        unsigned long long value = 0;
        if (std::sscanf(line, "VmRSS: %llu kB", &value) == 1) status.rssKiB = value;
        else if (std::sscanf(line, "VmHWM: %llu kB", &value) == 1) status.peakRssKiB = value;
    }
    std::fclose(file);
    return status;
}

bool wouldExceedResidentLimit(uint64_t extraBytes) {
    const MemoryStatus status = readMemoryStatus();
    return status.rssKiB * 1024ull + extraBytes > kResidentLimitBytes;
}

} // namespace brickdjp
