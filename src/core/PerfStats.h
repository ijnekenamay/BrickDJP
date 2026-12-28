#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

namespace brickdjp {

// Phase 0 measurement (audio-quality-roadmap.md): how much CPU the decode
// thread burns to render audio, how low the ring buffer dips, how long
// warm-cache renders take, and whether underruns occur. Accumulated over
// a window on the decode thread and flushed as one key=value log line.
struct PerfWindow {
    std::chrono::steady_clock::time_point started =
        std::chrono::steady_clock::now();
    double busySeconds = 0.0;       // decode-thread time spent rendering
    uint64_t renderedFrames = 0;    // 48 kHz frames pushed to the ring
    uint64_t ringMinBlocks = std::numeric_limits<uint64_t>::max();
    uint64_t warmRenders = 0;
    double warmSeconds = 0.0;
    uint64_t underrunsAtStart = 0;

    void addBusy(std::chrono::steady_clock::duration duration,
                 uint64_t frames) {
        busySeconds += std::chrono::duration<double>(duration).count();
        renderedFrames += frames;
    }
    void addWarm(std::chrono::steady_clock::duration duration) {
        ++warmRenders;
        warmSeconds += std::chrono::duration<double>(duration).count();
    }
    void sampleRing(uint64_t blocks) {
        ringMinBlocks = std::min(ringMinBlocks, blocks);
    }
    bool active() const { return renderedFrames > 0 || warmRenders > 0; }
    double wallSeconds(std::chrono::steady_clock::time_point now) const {
        return std::chrono::duration<double>(now - started).count();
    }
    void reset(std::chrono::steady_clock::time_point now,
               uint64_t underruns) {
        *this = PerfWindow{};
        started = now;
        underrunsAtStart = underruns;
    }
};

struct PerfContext {
    bool masterTempo = false;
    double tempoRate = 1.0;
    uint32_t sourceRate = 0;
    uint64_t ringBlocksNow = 0;
    uint64_t underrunsNow = 0;
};

inline std::string formatPerfLine(const PerfWindow& window,
                                  const PerfContext& context,
                                  std::chrono::steady_clock::time_point now) {
    const double wall = std::max(0.001, window.wallSeconds(now));
    const double audioSeconds =
        static_cast<double>(window.renderedFrames) / 48000.0;
    // busy/wall: share of one core actually used in this window.
    // busy/audio: cost of rendering one second of audio, as a share of
    // real time; this is the number that must stay well under 100%.
    const double cpuWallPct = 100.0 * window.busySeconds / wall;
    const double renderPct = audioSeconds > 0.0
        ? 100.0 * window.busySeconds / audioSeconds
        : 0.0;
    const uint64_t ringMin =
        window.ringMinBlocks == std::numeric_limits<uint64_t>::max()
            ? context.ringBlocksNow
            : window.ringMinBlocks;
    const uint64_t underrunDelta =
        context.underrunsNow >= window.underrunsAtStart
            ? context.underrunsNow - window.underrunsAtStart
            : 0;
    char buffer[512];
    std::snprintf(
        buffer, sizeof(buffer),
        "PERF mt=%d rate=%.4f src=%u cpu_wall_pct=%.1f render_pct=%.1f "
        "audio_s=%.1f ring_min=%llu ring_now=%llu warm=%llu warm_ms=%.0f "
        "underruns=%llu",
        context.masterTempo ? 1 : 0, context.tempoRate, context.sourceRate,
        cpuWallPct, renderPct, audioSeconds,
        static_cast<unsigned long long>(ringMin),
        static_cast<unsigned long long>(context.ringBlocksNow),
        static_cast<unsigned long long>(window.warmRenders),
        window.warmSeconds * 1000.0,
        static_cast<unsigned long long>(underrunDelta));
    return buffer;
}

} // namespace brickdjp
