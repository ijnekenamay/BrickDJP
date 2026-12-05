#pragma once

#include "decode/AudioDecoder.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace brickdjp {

// Detail (zoomed) waveform resolution. Change this one constant to retune it;
// the value is stored in the cache header, so caches built with another value
// are rebuilt automatically.
constexpr uint32_t kDetailPointsPerSecond = 300;
// Bump when the point format or the analysis changes.
constexpr uint32_t kDetailCacheVersion = 1;
constexpr uint64_t kMaxDetailPoints = kMaxTrackSeconds * kDetailPointsPerSecond;
constexpr std::size_t kMaxDetailCacheFiles = 64;

struct DetailPoint {
    uint8_t low = 0;
    uint8_t mid = 0;
    uint8_t high = 0;
};

struct DetailStats {
    double generationMs = 0.0;
    uint64_t points = 0;
    uint64_t cacheBytes = 0;
    bool fromCache = false;
};

// Streams the file through a fresh decoder in small windows and keeps only
// kDetailPointsPerSecond three-band peaks per second of audio.
bool analyzeDetailWaveform(const std::filesystem::path& file,
                           std::vector<DetailPoint>& points,
                           const std::atomic<bool>& cancel, std::string& error);

std::filesystem::path detailCachePath(const std::filesystem::path& cacheDirectory,
                                      const std::filesystem::path& file);
bool readDetailCache(const std::filesystem::path& cacheFile,
                     const std::filesystem::path& source,
                     std::vector<DetailPoint>& points);
bool writeDetailCache(const std::filesystem::path& cacheFile,
                      const std::filesystem::path& source,
                      const std::vector<DetailPoint>& points, std::string& error);

// Background analysis with a cache; never touches the audio path.
class DetailAnalyzer {
public:
    DetailAnalyzer();
    ~DetailAnalyzer();
    DetailAnalyzer(const DetailAnalyzer&) = delete;
    DetailAnalyzer& operator=(const DetailAnalyzer&) = delete;

    void setCacheDirectory(const std::filesystem::path& directory);
    void request(const std::filesystem::path& file);
    // True once when a new result for the latest request is available.
    bool poll(std::shared_ptr<const std::vector<DetailPoint>>& points);
    DetailStats stats() const;

private:
    void run();

    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::thread thread_;
    std::filesystem::path cacheDirectory_;
    std::filesystem::path pendingFile_;
    bool hasPending_ = false;
    bool stopping_ = false;
    uint64_t requestId_ = 0;
    std::atomic<uint64_t> latestRequestId_{0};
    std::atomic<bool> cancel_{false};
    uint64_t deliveredRevision_ = 0;
    uint64_t revision_ = 0;
    std::shared_ptr<const std::vector<DetailPoint>> result_;
    DetailStats stats_;
};

} // namespace brickdjp
