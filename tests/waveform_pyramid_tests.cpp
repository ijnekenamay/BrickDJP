#include "core/analysis/WaveformPyramid.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using djplayer::analysis::WaveformPeak;
using djplayer::analysis::WaveformPyramid;

const char* gTestName = "startup";

void expect(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "waveform_pyramid test failed: %s\n", gTestName);
        std::abort();
    }
}

void testInitialState() {
    gTestName = "Initial empty state";
    WaveformPyramid pyramid;
    expect(pyramid.empty());
    expect(pyramid.totalFrames() == 0);
    expect(pyramid.basePeakCount() == 0);

    const auto peak = pyramid.peakAtFrame(0);
    expect(peak.min_val == 0.0f && peak.max_val == 0.0f);

    std::vector<WaveformPeak> out(100);
    pyramid.extractOverview(out.data(), 100);
    for (const auto& p : out) {
        expect(p.min_val == 0.0f && p.max_val == 0.0f);
    }
}

void testGenerateSineWave() {
    gTestName = "Generate from 1s sine wave";
    WaveformPyramid pyramid;

    // 1 second @ 48kHz, amplitude 0.75
    constexpr std::size_t kFrames = 48'000;
    std::vector<float> pcm(kFrames * 2);
    for (std::size_t i = 0; i < kFrames; ++i) {
        const double t = static_cast<double>(i) / 48'000.0;
        const auto val = static_cast<float>(std::sin(2.0 * 3.1415926535 * 100.0 * t) * 0.75);
        pcm[i * 2 + 0] = val;
        pcm[i * 2 + 1] = val;
    }

    pyramid.generate(pcm.data(), kFrames, 2, 48'000);
    expect(!pyramid.empty());
    expect(pyramid.totalFrames() == kFrames);
    // 48000 / 320 = 150 peaks/sec (SPEC WAV-001)
    expect(pyramid.basePeakCount() == 150);

    // Verify peaks are bounded within [-0.75, +0.75]
    for (std::size_t i = 0; i < pyramid.basePeakCount(); ++i) {
        const auto peak = pyramid.peakAtFrame(i * 320);
        expect(peak.min_val >= -0.76f && peak.min_val <= 0.0f);
        expect(peak.max_val >= 0.0f && peak.max_val <= 0.76f);
        // Sine wave is active throughout
        expect(peak.max_val > 0.5f);
        expect(peak.min_val < -0.5f);
    }
}

void testOverviewExtraction() {
    gTestName = "Overview extraction";
    WaveformPyramid pyramid;

    constexpr std::size_t kFrames = 48'000 * 5;  // 5 seconds
    std::vector<float> pcm(kFrames * 2, 0.5f);
    pyramid.generate(pcm.data(), kFrames, 2, 48'000);

    constexpr std::size_t kOverviewPixels = 960;
    std::vector<WaveformPeak> overview(kOverviewPixels);
    pyramid.extractOverview(overview.data(), kOverviewPixels);

    for (std::size_t i = 0; i < kOverviewPixels; ++i) {
        expect(overview[i].max_val == 0.5f);
        expect(overview[i].min_val == 0.0f);
    }
}

void testEnlargedExtractionAndBounds() {
    gTestName = "Enlarged extraction bounds";
    WaveformPyramid pyramid;

    // 2 seconds @ 48kHz (frames: 0 .. 96000)
    constexpr std::size_t kFrames = 48'000 * 2;
    std::vector<float> pcm(kFrames * 2, 0.8f);
    pyramid.generate(pcm.data(), kFrames, 2, 48'000);

    constexpr std::size_t kPixels = 100;
    constexpr std::size_t kWindowFrames = 48'000;  // 1 second window
    std::vector<WaveformPeak> enlarged(kPixels);

    // 1. Center at 0 (start of track):
    // Left half (before 0) must be silence (0.0f), right half active (0.8f)
    pyramid.extractEnlarged(0, kWindowFrames, enlarged.data(), kPixels);
    for (std::size_t i = 0; i < 40; ++i) {
        expect(enlarged[i].max_val == 0.0f);
    }
    for (std::size_t i = 60; i < 100; ++i) {
        expect(enlarged[i].max_val == 0.8f);
    }

    // 2. Center at 48000 (middle of track):
    // Entire window active (0.8f)
    pyramid.extractEnlarged(48'000, kWindowFrames, enlarged.data(), kPixels);
    for (std::size_t i = 0; i < kPixels; ++i) {
        expect(enlarged[i].max_val == 0.8f);
    }

    // 3. Center at 96000 (end of track):
    // Left half active, right half silence
    pyramid.extractEnlarged(96'000, kWindowFrames, enlarged.data(), kPixels);
    for (std::size_t i = 0; i < 40; ++i) {
        expect(enlarged[i].max_val == 0.8f);
    }
    for (std::size_t i = 60; i < 100; ++i) {
        expect(enlarged[i].max_val == 0.0f);
    }
}

void testIncrementalAppend() {
    gTestName = "Incremental append vs full generate";
    WaveformPyramid p1;
    WaveformPyramid p2;

    constexpr std::size_t kTotalFrames = 3200;  // 10 peaks
    std::vector<float> pcm(kTotalFrames * 2);
    for (std::size_t i = 0; i < kTotalFrames * 2; ++i) {
        pcm[i] = static_cast<float>(i % 100) * 0.01f;
    }

    // Full generate
    p1.generate(pcm.data(), kTotalFrames, 2, 48'000);

    // Incremental append in chunks of 500 frames
    p2.clear();
    std::size_t offset = 0;
    while (offset < kTotalFrames) {
        const std::size_t chunk = std::min<std::size_t>(500, kTotalFrames - offset);
        p2.appendFrames(pcm.data() + offset * 2, chunk, 2);
        offset += chunk;
    }

    expect(p1.basePeakCount() == p2.basePeakCount());
    for (std::size_t i = 0; i < p1.basePeakCount(); ++i) {
        const auto peak1 = p1.peakAtFrame(i * 320);
        const auto peak2 = p2.peakAtFrame(i * 320);
        expect(std::abs(peak1.min_val - peak2.min_val) < 1e-6f);
        expect(std::abs(peak1.max_val - peak2.max_val) < 1e-6f);
    }
}

}  // namespace

int main() {
    testInitialState();
    testGenerateSineWave();
    testOverviewExtraction();
    testEnlargedExtractionAndBounds();
    testIncrementalAppend();

    std::printf("waveform_pyramid_tests passed\n");
    return 0;
}
