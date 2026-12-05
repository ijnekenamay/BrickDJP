// Detail waveform analysis, cache round trip, invalidation and cancellation.
#include "decode/DetailAnalyzer.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace brickdjp;

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

void put32(std::ofstream& f, uint32_t v) { f.write(reinterpret_cast<char*>(&v), 4); }
void put16(std::ofstream& f, uint16_t v) { f.write(reinterpret_cast<char*>(&v), 2); }

// First half 100 Hz, second half 6 kHz, mono 48 kHz.
void writeWav(const fs::path& path, int seconds) {
    const uint32_t rate = 48000;
    const uint32_t frames = rate * seconds;
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write("RIFF", 4); put32(f, 36 + frames * 2); f.write("WAVE", 4);
    f.write("fmt ", 4); put32(f, 16); put16(f, 1); put16(f, 1);
    put32(f, rate); put32(f, rate * 2); put16(f, 2); put16(f, 16);
    f.write("data", 4); put32(f, frames * 2);
    for (uint32_t i = 0; i < frames; ++i) {
        const double hz = i < frames / 2 ? 100.0 : 6000.0;
        const double s = 0.5 * std::sin(2.0 * 3.14159265358979 * hz * i / rate);
        put16(f, static_cast<uint16_t>(static_cast<int16_t>(s * 32767.0)));
    }
}

double meanBand(const std::vector<DetailPoint>& p, std::size_t a, std::size_t b,
                uint8_t DetailPoint::*band) {
    double sum = 0.0;
    for (std::size_t i = a; i < b; ++i) sum += p[i].*band;
    return sum / static_cast<double>(b - a);
}

} // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "brickdjp-detail-test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path wav = dir / "tone.wav";
    constexpr int kSeconds = 10;
    writeWav(wav, kSeconds);

    std::atomic<bool> cancel{false};
    std::vector<DetailPoint> points;
    std::string error;
    check(analyzeDetailWaveform(wav, points, cancel, error), "analyze succeeds");
    const std::size_t expected = static_cast<std::size_t>(kSeconds) * kDetailPointsPerSecond;
    check(points.size() + 2 >= expected && points.size() <= expected + 2,
          "point count equals duration x points/s");
    if (points.size() >= expected - 10) {
        const std::size_t n = points.size();
        check(meanBand(points, 30, n / 2 - 30, &DetailPoint::low) >
                  meanBand(points, 30, n / 2 - 30, &DetailPoint::high) * 3,
              "low tone is low-band dominant");
        check(meanBand(points, n / 2 + 30, n - 30, &DetailPoint::high) >
                  meanBand(points, n / 2 + 30, n - 30, &DetailPoint::low) * 3,
              "high tone is high-band dominant");
    }

    const fs::path cache = dir / "cache.wf";
    check(writeDetailCache(cache, wav, points, error), "cache write");
    check(fs::file_size(cache) == 36 + points.size() * 3, "cache size is header + 3 B/point");
    std::vector<DetailPoint> loaded;
    check(readDetailCache(cache, wav, loaded) && loaded.size() == points.size(),
          "cache round trip");
    check(!loaded.empty() && loaded[expected / 2].high == points[expected / 2].high,
          "cache content preserved");

    // Version bump -> rejected.
    {
        std::fstream f(cache, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(4);
        const uint32_t stale = kDetailCacheVersion - 1;
        f.write(reinterpret_cast<const char*>(&stale), 4);
    }
    check(!readDetailCache(cache, wav, loaded), "old cache version rejected");
    check(writeDetailCache(cache, wav, points, error), "cache rewrite");

    // Truncated -> rejected.
    fs::resize_file(cache, fs::file_size(cache) - 5);
    check(!readDetailCache(cache, wav, loaded), "truncated cache rejected");
    check(writeDetailCache(cache, wav, points, error), "cache rewrite 2");

    // Source changed -> rejected.
    fs::last_write_time(wav, fs::last_write_time(wav) + std::chrono::seconds(10));
    check(!readDetailCache(cache, wav, loaded), "changed source rejected");

    // Missing/garbage file -> rejected, never crashes.
    check(!readDetailCache(dir / "missing.wf", wav, loaded), "missing cache rejected");

    // Cancel.
    std::atomic<bool> stop{true};
    std::vector<DetailPoint> cancelled;
    check(!analyzeDetailWaveform(wav, cancelled, stop, error), "cancelled analysis fails");

    // Background analyzer: miss, then hit.
    DetailAnalyzer analyzer;
    analyzer.setCacheDirectory(dir / "waveform-cache");
    for (int pass = 0; pass < 2; ++pass) {
        analyzer.request(wav);
        std::shared_ptr<const std::vector<DetailPoint>> result;
        for (int i = 0; i < 500 && !result; ++i) {
            analyzer.poll(result);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        check(result && result->size() + 2 >= expected, "analyzer delivers result");
        check(analyzer.stats().fromCache == (pass == 1), "second request hits cache");
    }

    fs::remove_all(dir);
    return failures == 0 ? 0 : 1;
}
