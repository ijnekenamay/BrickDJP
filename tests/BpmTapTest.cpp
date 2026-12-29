#include "core/BpmGrid.h"
#include "core/GridRefine.h"
#include "core/BpmStore.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace brickdjp;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}
bool near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }

void testTapBasics() {
    TapTracker t;
    uint32_t now = 10000;
    auto r = t.tap(now, std::nullopt);
    check(!r.updated, "first tap gives no BPM");
    now += 500;
    r = t.tap(now, std::nullopt);
    check(r.updated && !r.confirmed && near(r.bpm, 120.0, 0.001), "2nd tap: provisional 120");
    now += 500;
    r = t.tap(now, std::nullopt);
    check(r.updated && !r.confirmed, "3rd tap still provisional");
    now += 500;
    r = t.tap(now, std::nullopt);
    check(r.updated && r.confirmed, "4th tap confirmed");
}

void testJitterAndOutlier() {
    TapTracker t;
    const int offsets[] = {0, 15, -12, 20, -18, 10, -5, 12, -9};
    uint32_t base = 5000;
    TapTracker::Result r;
    for (int i = 0; i < 9; ++i) {
        r = t.tap(base + static_cast<uint32_t>(i * 500 + offsets[i] + 100), std::nullopt);
    }
    check(r.confirmed && near(r.bpm, 120.0, 2.0), "jittered taps stay near 120");

    TapTracker o;
    uint32_t now = 1000;
    for (int i = 0; i < 6; ++i) { o.tap(now, std::nullopt); now += 500; }
    now += 400;  // one 900 ms interval
    o.tap(now, std::nullopt);
    now += 500;
    r = o.tap(now, std::nullopt);
    check(near(r.bpm, 120.0, 0.5), "single outlier does not move the median");
}

void testResetAndRange() {
    TapTracker t;
    uint32_t now = 0;
    t.tap(now += 100, std::nullopt);
    t.tap(now += 500, std::nullopt);
    auto r = t.tap(now += 2000, std::nullopt);
    check(!r.updated && t.intervalCount() == 0, "gap >= 2 s resets the run");
    r = t.tap(now += 500, std::nullopt);
    check(r.updated && near(r.bpm, 120.0, 0.01), "run restarts after reset");

    TapTracker fast;
    fast.tap(1000, std::nullopt);
    r = fast.tap(1200, std::nullopt);  // 300 BPM: ignored
    check(!r.updated, "interval above 250 BPM ignored");
    r = fast.tap(1500, std::nullopt);
    check(r.updated && near(r.bpm, 120.0, 0.01), "ignored tap does not break the run");

    TapTracker slow;
    slow.tap(1000, std::nullopt);
    r = slow.tap(2600, std::nullopt);  // 37.5 BPM: ignored, run restarts
    check(!r.updated, "interval below 40 BPM ignored");
    r = slow.tap(3100, std::nullopt);
    check(r.updated && near(r.bpm, 120.0, 0.01), "run restarts from the slow tap");

    TapTracker edge;
    edge.tap(0, std::nullopt);
    r = edge.tap(240, std::nullopt);
    check(r.updated && near(r.bpm, 250.0, 0.01), "250 BPM accepted");
    TapTracker edge2;
    edge2.tap(0, std::nullopt);
    r = edge2.tap(1500, std::nullopt);
    check(r.updated && near(r.bpm, 40.0, 0.01), "40 BPM accepted");
}

void testTimestampWrap() {
    TapTracker t;
    t.tap(0xFFFFFF00u, std::nullopt);
    const auto r = t.tap(0xFFFFFF00u + 500u, std::nullopt);
    check(r.updated && near(r.bpm, 120.0, 0.01), "timestamp wraparound");
}

void testTempoCorrection() {
    check(near(originalBpmFromTap(126.0, 5.0), 120.0, 1e-9), "+5% tap 126 -> 120");
    check(near(originalBpmFromTap(114.0, -5.0), 120.0, 1e-9), "-5% tap 114 -> 120");

    BpmModel playing;
    playing.tapAt(1000, 0, 5.0, 0);
    auto r = playing.tapAt(1500, 24000, 5.0, 0);
    check(r.updated && near(playing.bpm, 120.0 / 1.05, 0.01), "playing tap corrected by tempo%");
    BpmModel stopped;
    stopped.tapAt(1000, std::nullopt, 5.0, 0);
    stopped.tapAt(1500, std::nullopt, 5.0, 0);
    check(near(stopped.bpm, 120.0, 0.01), "stopped tap not corrected");
}

void testPhase() {
    BpmModel m;
    const double beat = 24000.0;
    for (int i = 0; i < 6; ++i) {
        const int jitter = (i % 2 ? 40 : -30);
        m.tapAt(1000 + static_cast<uint32_t>(i * 500),
                static_cast<int64_t>(1000 + i * beat + jitter), 0.0, 0);
    }
    check(m.set && near(static_cast<double>(m.phase), 1000.0, 60.0), "phase from tap positions");

    TapTracker wrap;
    const int64_t pos[] = {23990, 24000 * 2 + 10, 24000 * 3 - 5, 24000 * 4 + 3};
    for (int i = 0; i < 4; ++i) wrap.tap(1000 + static_cast<uint32_t>(i * 500), pos[i]);
    double phase = 0.0;
    check(wrap.phase(beat, phase), "phase available");
    const double d = std::min(phase, beat - phase);
    check(d < 40.0, "phase median handles wraparound near the beat boundary");

    BpmModel s;
    s.tapAt(1000, std::nullopt, 0.0, 30000);
    s.tapAt(1500, std::nullopt, 0.0, 30000);
    check(s.phase == 6000, "stopped tap: phase from cue point");
    BpmModel s2;
    s2.tapAt(1000, std::nullopt, 0.0, 0);
    s2.tapAt(1500, std::nullopt, 0.0, 0);
    check(s2.phase == 0, "stopped tap without cue: track start");

    check(tapSongPosition(100000, 1020, 1000, 1.0, 0.0) == 100000 - 960, "event age compensation");
    check(tapSongPosition(100000, 1020, 1000, 1.0, 10.0) == 100000 - 960 - 480,
          "output latency subtracted");
    check(tapSongPosition(100, 1020, 1000, 1.0, 0.0) == 0, "position clamps at 0");
}

void testCorrections() {
    BpmModel m;
    check(!m.scale(2.0) && !m.nudge(0.1) && !m.shiftPhaseMs(1.0), "edits disabled while unset");
    m.load(100.0, 5000);
    check(m.scale(2.0) && near(m.bpm, 200.0, 1e-9), "x2");
    check(m.scale(0.5) && near(m.bpm, 100.0, 1e-9), "/2");
    check(m.scale(4.0) && near(m.bpm, kBpmMax, 1e-9), "x2 clamps at max");
    m.load(40.0, 0);
    m.scale(0.5);
    check(near(m.bpm, kBpmMin, 1e-9), "/2 clamps at min");
    m.load(120.0, 0);
    m.nudge(0.01);
    check(near(m.bpm, 120.01, 1e-9), "+0.01");
    m.nudge(-0.1);
    check(near(m.bpm, 119.91, 1e-9), "-0.1");
    m.load(120.0, 100);
    m.shiftPhaseMs(1.0);
    check(m.phase == 148, "+1 ms = 48 frames");
    m.shiftPhaseMs(-10.0);
    check(m.phase == 148 - 480 + 24000, "-10 ms wraps into the beat");
    m.clear();
    check(!m.set && m.bpm == 0.0 && m.dirty, "clear -> unset");
}

void testFormat() {
    check(formatBpmText(0.0) == "----", "unset shows ----");
    check(formatBpmText(-1.0) == "----", "negative shows ----");
    check(formatBpmText(std::nan("")) == "----", "NaN shows ----");
    check(formatBpmText(123.456) == "123.46", "two decimals");
}

void testStore() {
    const fs::path dir = fs::temp_directory_path() / "brickdjp_bpm_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const fs::path track = dir / "song.wav";
    { std::ofstream(track, std::ios::binary) << "x"; }
    const fs::path cache = bpmCachePath(dir / "bpm-cache", track);

    BpmRecord in;
    in.saved = true;
    in.bpm = 127.35;
    in.phaseFrames = 12345;
    std::string error;
    check(writeBpmRecord(cache, in, error), "write");
    BpmRecord out;
    check(readBpmRecord(cache, out) && out.saved && near(out.bpm, 127.35, 1e-12) &&
              out.phaseFrames == 12345, "round trip");
    check(!fs::exists(fs::path(cache.string() + ".tmp")), "tmp file renamed away");

    BpmRecord bad;
    bad.saved = true;
    bad.bpm = 1000.0;
    check(!writeBpmRecord(cache, bad, error), "out-of-range BPM refused");

    auto rewrite = [&](auto mutate) {
        std::ifstream f(cache, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        f.close();
        mutate(bytes);
        std::ofstream o(cache, std::ios::binary | std::ios::trunc);
        o.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    writeBpmRecord(cache, in, error);
    rewrite([](std::string& b) { b[13] ^= 0x55; });
    check(!readBpmRecord(cache, out) && !out.saved, "flipped byte -> unset");
    writeBpmRecord(cache, in, error);
    rewrite([](std::string& b) { b.resize(10); });
    check(!readBpmRecord(cache, out), "truncated -> unset");
    writeBpmRecord(cache, in, error);
    rewrite([](std::string& b) { b[4] = 2; });
    check(!readBpmRecord(cache, out), "wrong version -> unset");
    writeBpmRecord(cache, in, error);
    rewrite([](std::string& b) { b += "extra"; });
    check(!readBpmRecord(cache, out), "oversized -> unset");
    rewrite([](std::string& b) { b.assign(32, '\xFF'); });
    check(!readBpmRecord(cache, out), "garbage -> unset");
    check(!readBpmRecord(dir / "missing.bpm", out), "missing -> unset");

    // A changed file (size/mtime identity) must not reuse the old record.
    writeBpmRecord(cache, in, error);
    { std::ofstream(track, std::ios::binary | std::ios::app) << "more data"; }
    check(bpmCachePath(dir / "bpm-cache", track) != cache, "modified track gets a new key");
    fs::remove_all(dir, ec);
}

} // namespace

void testSnappedTaps() {
    // Timestamps jitter by tens of ms, but snapped positions sit exactly
    // on beats of 24000 frames (120 BPM) starting at frame 1000, while
    // the deck runs at +5%. BPM and phase must come from the positions.
    BpmModel m;
    const int jitterMs[] = {0, 35, -28, 42, -15, 20};
    for (int i = 0; i < 6; ++i) {
        m.tapAt(1000 + static_cast<uint32_t>(i * 476 + jitterMs[i] + 100),
                static_cast<int64_t>(1000 + i * 24000), 5.0, 0, true);
    }
    check(m.set && near(m.bpm, 120.0, 0.01),
          "snapped positions give exact BPM despite tap jitter");
    check(near(static_cast<double>(m.phase), 1000.0, 1.0),
          "snapped positions give exact phase");

    // One unsnapped tap in the run falls back to timestamp BPM.
    BpmModel mixed;
    for (int i = 0; i < 6; ++i) {
        mixed.tapAt(1000 + static_cast<uint32_t>(i * 500),
                    static_cast<int64_t>(1000 + i * 24000), 0.0, 0, i != 3);
    }
    check(mixed.set && near(mixed.bpm, 120.0, 0.5),
          "mixed snapped/unsnapped still near 120");
}

void testGridRefine() {
    std::vector<float> onset(300 * 60, 0.0f);
    const double beat = 48000.0 * 60.0 / 128.0;
    for (double pos = 10000.0; pos < 48000.0 * 60.0; pos += beat) {
        const std::size_t i = static_cast<std::size_t>(pos / 160.0 + 0.5);
        if (i < onset.size()) onset[i] = 1.0f;
    }
    const auto r = brickdjp::refineGrid(onset, 160.0, 126.0, 5000.0);
    check(r.refined && near(r.bpm, 128.0, 0.1), "grid refine bpm");
    check(near(r.phaseFrames, 10000.0, 500.0), "grid refine phase");
}

int main() {
    testTapBasics();
    testJitterAndOutlier();
    testResetAndRange();
    testTimestampWrap();
    testTempoCorrection();
    testPhase();
    testSnappedTaps();
    testCorrections();
    testFormat();
    testStore();
    testGridRefine();
    if (failures) return 1;
    std::puts("bpm tap tests passed");
    return 0;
}
