// Measures detail waveform generation. Usage: brickdjp_detail_probe <file>
#include "decode/DetailAnalyzer.h"

#include <atomic>
#include <chrono>
#include <cstdio>

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::atomic<bool> cancel{false};
    std::vector<brickdjp::DetailPoint> points;
    std::string error;
    const auto start = std::chrono::steady_clock::now();
    const bool ok = brickdjp::analyzeDetailWaveform(argv[1], points, cancel, error);
    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    std::printf("ok=%d points=%zu generation_ms=%.0f cache_bytes=%zu %s\n", ok,
                points.size(), ms, points.size() * 3 + 36, error.c_str());
    return ok ? 0 : 1;
}
