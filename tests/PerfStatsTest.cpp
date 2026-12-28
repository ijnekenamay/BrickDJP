#include "core/PerfStats.h"

#include <chrono>
#include <cstdio>
#include <string>

int main() {
    using namespace brickdjp;
    using namespace std::chrono;
    bool ok = true;
    const auto check = [&](bool value, const char* message) {
        if (!value) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ok = false;
        }
    };

    PerfWindow window;
    const auto start = steady_clock::now();
    window.reset(start, 3);
    check(!window.active(), "empty window inactive");
    // 0.5 s busy rendering 48000 frames (1 s of audio).
    window.addBusy(milliseconds(500), 48000);
    window.addWarm(milliseconds(120));
    window.sampleRing(900);
    window.sampleRing(1400);
    window.sampleRing(512);
    check(window.active(), "window active after work");
    check(window.ringMinBlocks == 512, "ring minimum tracked");

    PerfContext context;
    context.masterTempo = true;
    context.tempoRate = 1.08;
    context.sourceRate = 44100;
    context.ringBlocksNow = 1406;
    context.underrunsNow = 5;
    const std::string line =
        formatPerfLine(window, context, start + seconds(5));
    std::fprintf(stderr, "%s\n", line.c_str());
    check(line.find("mt=1") != std::string::npos, "mt flag");
    check(line.find("rate=1.0800") != std::string::npos, "rate");
    check(line.find("src=44100") != std::string::npos, "source rate");
    // 0.5 s busy over 5 s wall = 10% of one core.
    check(line.find("cpu_wall_pct=10.0") != std::string::npos, "cpu wall");
    // 0.5 s busy per 1 s of audio = 50% of real time.
    check(line.find("render_pct=50.0") != std::string::npos, "render pct");
    check(line.find("ring_min=512") != std::string::npos, "ring min");
    check(line.find("warm=1 warm_ms=120") != std::string::npos, "warm");
    check(line.find("underruns=2") != std::string::npos, "underrun delta");

    window.reset(start + seconds(5), 5);
    check(!window.active(), "reset clears window");
    check(window.underrunsAtStart == 5, "reset records underruns");
    return ok ? 0 : 1;
}
