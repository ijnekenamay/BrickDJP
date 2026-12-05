#pragma once

#include <cstdint>

namespace brickdjp {

// Application-wide resident memory ceiling.
constexpr uint64_t kResidentLimitBytes = 128ull * 1024 * 1024;

struct MemoryStatus {
    uint64_t rssKiB = 0;
    uint64_t peakRssKiB = 0;
};

// Reads VmRSS / VmHWM from /proc/self/status (zeros where unavailable).
MemoryStatus readMemoryStatus();

// True when adding extraBytes to the current RSS would exceed the limit.
bool wouldExceedResidentLimit(uint64_t extraBytes);

} // namespace brickdjp
