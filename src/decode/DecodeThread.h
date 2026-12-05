#pragma once

#include "audio/AudioEngine.h"
#include "core/WavePoint.h"
#include "decode/AudioDecoder.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace brickdjp {

struct TrackLoadResult {
    uint64_t requestId = 0;
    uint64_t generation = 0;
    std::string format;
    uint64_t frames = 0;
    int sourceRate = 0;
    std::string error;
};

class DecodeThread {
public:
    explicit DecodeThread(AudioEngine& audio);
    ~DecodeThread();

    bool start(std::string& error);
    void stop();
    bool load(const std::filesystem::path& path, uint64_t& requestId);
    void setWarmTargets(const std::array<uint64_t, kWarmTargetCount>& targets);
    bool takeResult(TrackLoadResult& result);
    bool takeWaveform(std::vector<WavePoint>& waveform);

private:
    struct LoadRequest {
        std::filesystem::path path;
        uint64_t requestId = 0;
    };

    void run();
    void publishResult(TrackLoadResult result);
    void resetWaveform();
    void addWaveformFrames(const int16_t* samples, std::size_t frames,
                           uint64_t startFrame, uint64_t totalFrames);

    AudioEngine& audio_;
    std::thread thread_;
    std::mutex commandMutex_;
    std::condition_variable commandCondition_;
    std::optional<LoadRequest> pendingLoad_;
    uint64_t nextLoadRequestId_ = 0;
    std::atomic<uint64_t> latestLoadRequestId_{0};
    std::array<uint64_t, kWarmTargetCount> pendingWarmTargets_{};
    uint64_t warmTargetsRevision_ = 0;
    bool stopping_ = false;
    bool started_ = false;
    std::mutex resultMutex_;
    std::deque<TrackLoadResult> results_;
    std::mutex waveformMutex_;
    std::vector<WavePoint> waveformSnapshot_;
    uint64_t waveformRevision_ = 0;
    uint64_t deliveredWaveformRevision_ = 0;
    std::array<double, 920> waveformSums_{};
    std::array<uint64_t, 920> waveformCounts_{};
    std::array<float, 920> waveformPeaks_{};
};

} // namespace brickdjp
