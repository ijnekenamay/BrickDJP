#include "decode/DetailAnalyzer.h"

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>

#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace brickdjp {
namespace fs = std::filesystem;
namespace {

constexpr uint32_t kOutputRate = 48000;
constexpr uint64_t kChunkFrames = 4096;
// One-pole split points: low < kLowSplitHz < mid < kHighSplitHz < high.
constexpr double kLowSplitHz = 250.0;
constexpr double kHighSplitHz = 2500.0;
constexpr double kPi = 3.14159265358979323846;
// Peaks are square-root compressed, then scaled per band so quiet bands show.
constexpr float kLowGain = 1.0f;
constexpr float kMidGain = 2.0f;
constexpr float kHighGain = 3.0f;
constexpr char kCacheMagic[4] = {'B', 'D', 'J', 'W'};
constexpr std::size_t kHeaderBytes = 36;

uint8_t quantize(float peak, float gain) {
    const float value = std::sqrt(std::clamp(peak * gain, 0.0f, 1.0f));
    return static_cast<uint8_t>(std::lround(value * 255.0f));
}

void putU32(unsigned char* out, uint32_t value) {
    for (int i = 0; i < 4; ++i) out[i] = static_cast<unsigned char>(value >> (8 * i));
}

void putU64(unsigned char* out, uint64_t value) {
    for (int i = 0; i < 8; ++i) out[i] = static_cast<unsigned char>(value >> (8 * i));
}

uint32_t getU32(const unsigned char* in) {
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) value |= static_cast<uint32_t>(in[i]) << (8 * i);
    return value;
}

uint64_t getU64(const unsigned char* in) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= static_cast<uint64_t>(in[i]) << (8 * i);
    return value;
}

bool sourceIdentity(const fs::path& source, uint64_t& size, uint64_t& mtime) {
    std::error_code ec;
    const auto fileSize = fs::file_size(source, ec);
    if (ec) return false;
    const auto written = fs::last_write_time(source, ec);
    if (ec) return false;
    size = static_cast<uint64_t>(fileSize);
    mtime = static_cast<uint64_t>(written.time_since_epoch().count());
    return true;
}

void evictOldCaches(const fs::path& directory) {
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it->path().extension() != ".wf") continue;
        std::error_code timeError;
        const auto written = fs::last_write_time(it->path(), timeError);
        if (!timeError) files.emplace_back(written, it->path());
    }
    if (files.size() <= kMaxDetailCacheFiles) return;
    std::sort(files.begin(), files.end());
    for (std::size_t i = 0; i + kMaxDetailCacheFiles < files.size(); ++i) {
        std::error_code removeError;
        fs::remove(files[i].second, removeError);
    }
}

} // namespace

bool analyzeDetailWaveform(const fs::path& file, std::vector<DetailPoint>& points,
                           const std::atomic<bool>& cancel, std::string& error) {
    points.clear();
    std::unique_ptr<AudioDecoder> decoder = createAudioDecoder(file);
    if (!decoder) {
        error = "TRACK UNSUPPORTED";
        return false;
    }
    if (!decoder->open(file, error)) return false;
    const AudioFormat format = decoder->format();
    if (!isValidAudioFormat(format.sampleRate, format.channels, format.frames)) {
        error = "TRACK INVALID";
        return false;
    }
    const uint64_t pointCount = (format.frames * kDetailPointsPerSecond +
                                 format.sampleRate - 1) / format.sampleRate;
    if (pointCount == 0 || pointCount > kMaxDetailPoints) {
        error = "TRACK INVALID";
        return false;
    }
    points.assign(static_cast<std::size_t>(pointCount), DetailPoint{});

    const double lowCoefficient =
        1.0 - std::exp(-2.0 * kPi * kLowSplitHz / format.sampleRate);
    const double highCoefficient =
        1.0 - std::exp(-2.0 * kPi * kHighSplitHz / format.sampleRate);
    double lowState = 0.0;
    double highState = 0.0;
    float lowPeak = 0.0f;
    float midPeak = 0.0f;
    float highPeak = 0.0f;
    uint64_t currentPoint = 0;
    uint64_t frameCursor = 0;
    const auto flushPoint = [&]() {
        points[static_cast<std::size_t>(currentPoint)] = {
            quantize(lowPeak, kLowGain), quantize(midPeak, kMidGain),
            quantize(highPeak, kHighGain)};
        lowPeak = midPeak = highPeak = 0.0f;
    };

    std::vector<int16_t> buffer(static_cast<std::size_t>(kChunkFrames) * format.channels);
    // frameCursor grows on every pass (decoded or skipped), so this is bounded.
    while (frameCursor < format.frames) {
        if (cancel.load(std::memory_order_relaxed)) {
            error = "CANCELLED";
            points.clear();
            return false;
        }
        const uint64_t request = std::min(kChunkFrames, format.frames - frameCursor);
        std::string readError;
        uint64_t got = decoder->readFrames(buffer.data(), request, readError);
        if (!readError.empty() || got == 0) {
            if (readError.empty()) break;
            if (!decoder->seek(frameCursor + request)) break;
            std::fill(buffer.begin(), buffer.end(), int16_t{0});
            got = request;
        }
        got = std::min(got, request);
        for (uint64_t i = 0; i < got; ++i) {
            const int16_t* frame = buffer.data() + i * format.channels;
            double sum = 0.0;
            for (uint32_t c = 0; c < format.channels; ++c) sum += frame[c];
            const double x = sum / (32768.0 * format.channels);
            lowState += lowCoefficient * (x - lowState);
            highState += highCoefficient * (x - highState);
            const uint64_t index = std::min<uint64_t>(
                pointCount - 1, (frameCursor + i) * kDetailPointsPerSecond /
                                    format.sampleRate);
            if (index != currentPoint) {
                flushPoint();
                currentPoint = index;
            }
            lowPeak = std::max(lowPeak, static_cast<float>(std::abs(lowState)));
            midPeak = std::max(midPeak,
                               static_cast<float>(std::abs(highState - lowState)));
            highPeak = std::max(highPeak, static_cast<float>(std::abs(x - highState)));
        }
        frameCursor += got;
    }
    flushPoint();
    error.clear();
    return true;
}

fs::path detailCachePath(const fs::path& cacheDirectory, const fs::path& file) {
    uint64_t size = 0;
    uint64_t mtime = 0;
    sourceIdentity(file, size, mtime);
    uint64_t hash = 1469598103934665603ull;
    const auto mix = [&hash](uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            hash ^= (value >> (8 * i)) & 0xFFu;
            hash *= 1099511628211ull;
        }
    };
    for (unsigned char c : file.u8string()) mix(c);
    mix(size);
    mix(mtime);
    char name[40];
    std::snprintf(name, sizeof(name), "%016llx.wf",
                  static_cast<unsigned long long>(hash));
    return cacheDirectory / name;
}

bool readDetailCache(const fs::path& cacheFile, const fs::path& source,
                     std::vector<DetailPoint>& points) {
    uint64_t size = 0;
    uint64_t mtime = 0;
    if (!sourceIdentity(source, size, mtime)) return false;
    std::ifstream in(cacheFile, std::ios::binary);
    if (!in) return false;
    unsigned char header[kHeaderBytes];
    if (!in.read(reinterpret_cast<char*>(header), sizeof(header))) return false;
    if (std::memcmp(header, kCacheMagic, 4) != 0 ||
        getU32(header + 4) != kDetailCacheVersion ||
        getU32(header + 8) != kDetailPointsPerSecond ||
        getU64(header + 20) != size || getU64(header + 28) != mtime) {
        return false;
    }
    const uint64_t count = getU64(header + 12);
    if (count == 0 || count > kMaxDetailPoints) return false;
    std::error_code ec;
    const auto cacheSize = fs::file_size(cacheFile, ec);
    if (ec || cacheSize != kHeaderBytes + count * 3) return false;
    std::vector<unsigned char> raw(static_cast<std::size_t>(count) * 3);
    if (!in.read(reinterpret_cast<char*>(raw.data()),
                 static_cast<std::streamsize>(raw.size()))) {
        return false;
    }
    points.resize(static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < points.size(); ++i) {
        points[i] = {raw[i * 3], raw[i * 3 + 1], raw[i * 3 + 2]};
    }
    return true;
}

bool writeDetailCache(const fs::path& cacheFile, const fs::path& source,
                      const std::vector<DetailPoint>& points, std::string& error) {
    uint64_t size = 0;
    uint64_t mtime = 0;
    if (!sourceIdentity(source, size, mtime) || points.empty() ||
        points.size() > kMaxDetailPoints) {
        error = "WAVEFORM CACHE INVALID";
        return false;
    }
    std::error_code ec;
    fs::create_directories(cacheFile.parent_path(), ec);
    fs::path temporary = cacheFile;
    temporary += ".tmp";
    unsigned char header[kHeaderBytes];
    std::memcpy(header, kCacheMagic, 4);
    putU32(header + 4, kDetailCacheVersion);
    putU32(header + 8, kDetailPointsPerSecond);
    putU64(header + 12, points.size());
    putU64(header + 20, size);
    putU64(header + 28, mtime);
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(header), sizeof(header));
        std::vector<unsigned char> raw(points.size() * 3);
        for (std::size_t i = 0; i < points.size(); ++i) {
            raw[i * 3] = points[i].low;
            raw[i * 3 + 1] = points[i].mid;
            raw[i * 3 + 2] = points[i].high;
        }
        out.write(reinterpret_cast<const char*>(raw.data()),
                  static_cast<std::streamsize>(raw.size()));
        out.flush();
        if (!out) {
            error = "WAVEFORM CACHE WRITE FAILED";
            out.close();
            fs::remove(temporary, ec);
            return false;
        }
    }
    fs::rename(temporary, cacheFile, ec);
    if (ec) {
        fs::remove(cacheFile, ec);
        std::error_code renameError;
        fs::rename(temporary, cacheFile, renameError);
        if (renameError) {
            error = "WAVEFORM CACHE RENAME FAILED";
            fs::remove(temporary, ec);
            return false;
        }
    }
    evictOldCaches(cacheFile.parent_path());
    return true;
}

DetailAnalyzer::DetailAnalyzer() = default;

DetailAnalyzer::~DetailAnalyzer() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        cancel_.store(true);
    }
    condition_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void DetailAnalyzer::setCacheDirectory(const fs::path& directory) {
    std::lock_guard<std::mutex> lock(mutex_);
    cacheDirectory_ = directory;
}

void DetailAnalyzer::request(const fs::path& file) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!thread_.joinable()) {
            try {
                thread_ = std::thread(&DetailAnalyzer::run, this);
            } catch (const std::system_error& exception) {
                SDL_Log("DETAIL WAVEFORM THREAD START FAILED: %s", exception.what());
                return;
            }
        }
        cancel_.store(true);
        pendingFile_ = file;
        hasPending_ = true;
        ++requestId_;
        latestRequestId_.store(requestId_);
        result_.reset();
        stats_ = {};
        ++revision_;
    }
    condition_.notify_all();
}

bool DetailAnalyzer::poll(std::shared_ptr<const std::vector<DetailPoint>>& points) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (revision_ == deliveredRevision_) return false;
    deliveredRevision_ = revision_;
    points = result_;
    return true;
}

DetailStats DetailAnalyzer::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}

void DetailAnalyzer::run() {
#if defined(__linux__)
    // Keep analysis behind the audio and decode threads.
    if (setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10) != 0) {
        SDL_Log("DETAIL WAVEFORM: LOWER PRIORITY UNAVAILABLE");
    }
#endif
    for (;;) {
        fs::path file;
        fs::path cacheDirectory;
        uint64_t id = 0;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [this] { return stopping_ || hasPending_; });
            if (stopping_) return;
            file = pendingFile_;
            cacheDirectory = cacheDirectory_;
            id = requestId_;
            hasPending_ = false;
            cancel_.store(false);
        }

        const auto started = std::chrono::steady_clock::now();
        auto points = std::make_shared<std::vector<DetailPoint>>();
        DetailStats stats;
        const fs::path cacheFile = cacheDirectory.empty()
            ? fs::path{} : detailCachePath(cacheDirectory, file);
        bool ok = !cacheFile.empty() && readDetailCache(cacheFile, file, *points);
        stats.fromCache = ok;
        std::string error;
        if (!ok) {
            ok = analyzeDetailWaveform(file, *points, cancel_, error);
            if (ok && !cacheFile.empty()) {
                std::string cacheError;
                if (!writeDetailCache(cacheFile, file, *points, cacheError)) {
                    SDL_Log("%s", cacheError.c_str());
                }
            }
        }
        stats.generationMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started).count();
        stats.points = points->size();
        stats.cacheBytes = points->size() * 3 + kHeaderBytes;

        std::lock_guard<std::mutex> lock(mutex_);
        if (id != latestRequestId_.load()) continue;
        if (ok) {
            result_ = std::move(points);
            stats_ = stats;
            ++revision_;
            SDL_Log("DETAIL WAVEFORM: %llu points in %.0f ms (%s)",
                    static_cast<unsigned long long>(stats.points),
                    stats.generationMs, stats.fromCache ? "cache" : "analyzed");
        } else if (error != "CANCELLED") {
            SDL_Log("DETAIL WAVEFORM FAILED: %s", error.c_str());
        }
    }
}

} // namespace brickdjp
