#include "decode/DecodeThread.h"

#include "core/MemoryBudget.h"
#include "core/PerfStats.h"

#include <SDL.h>
#include "audio/TimeStretch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

namespace brickdjp {
namespace {

constexpr uint32_t kOutputRate = 48000;
constexpr uint64_t kInputBlockFrames = 4096;
constexpr std::size_t kWaveformPoints = 920;
// Upper bound on loop passes per block/window, so corrupt input cannot spin forever.
constexpr uint32_t kMaxLoopPasses = 1u << 20;
// Per-load working set: decoder state, SDL stream, time-stretch and one warm window.
constexpr uint64_t kLoadReserveBytes = 24ull * 1024 * 1024;
constexpr std::size_t kStretchedBlockFrames = kAudioBlockFrames;

uint64_t outputFrameCount(uint64_t sourceFrames, uint32_t sourceRate) {
    return (sourceFrames / sourceRate) * kOutputRate +
           (sourceFrames % sourceRate) * kOutputRate / sourceRate;
}

uint64_t sourceFrameAt(uint64_t outputFrame, uint32_t sourceRate) {
    return (outputFrame / kOutputRate) * sourceRate +
           (outputFrame % kOutputRate) * sourceRate / kOutputRate;
}

uint64_t stretchLatencyFrames(const TimeStretcher& stretcher) {
    // Context decoded before the seek target so the spectral stretcher
    // is fully warmed up when the target itself is reached.
    return static_cast<uint64_t>(stretcher.contextFrames());
}

// Master Tempo headroom: spectral stretching can overshoot by ~2 dB.
// Feed at -2 dB and make up +2 dB with a soft knee instead of hard
// clipping, so club-mastered peaks survive into the output limiter.
constexpr float kStretchInputGain = 0.79432823f;   // -2 dB
constexpr float kStretchOutputGain = 1.2589254f;   // +2 dB

int16_t stretchOutputSample(float sample) {
    float value = sample * kStretchOutputGain;
    constexpr float knee = 0.85f;
    const float magnitude = std::abs(value);
    if (magnitude > knee) {
        const float excess = (magnitude - knee) / (1.0f - knee);
        value = std::copysign(
            knee + (1.0f - knee) * std::tanh(excess), value);
    }
    return static_cast<int16_t>(
        std::clamp(std::round(value * 32767.0f), -32768.0f, 32767.0f));
}

enum class StretchBlockResult {
    Ready,
    LoopRestarted,
    Finished,
    Failed
};

StretchBlockResult fillStretchedBlock(
    AudioDecoder& decoder, SDL_AudioStream* stream,
    TimeStretcher& stretcher, const AudioFormat& format,
    uint64_t loopIn, uint64_t boundary, bool looping, double tempoRate,
    uint64_t& trimUntil,
    int16_t* input, int16_t* converted, float* stretched,
    int16_t* output, double& sourceCursor, uint64_t& decoderCursor,
    uint64_t& converterCursor, bool& sourceEnded, bool& converterFlushed,
    bool& stretcherFlushed, std::size_t& outputFrames, std::string& error) {
    outputFrames = 0;
    for (uint32_t passes = 0;; ++passes) {
        if (passes > kMaxLoopPasses) {
            error = "TRACK INVALID";
            return StretchBlockResult::Failed;
        }
        if (sourceCursor >= static_cast<double>(boundary)) {
            if (!looping) return StretchBlockResult::Finished;
            if (!decoder.seek(sourceFrameAt(loopIn, format.sampleRate))) {
                error = "LOOP SEEK FAILED";
                return StretchBlockResult::Failed;
            }
            SDL_AudioStreamClear(stream);
            stretcher.clear();
            stretcher.setTempo(tempoRate);
            sourceCursor = static_cast<double>(loopIn);
            trimUntil = loopIn;
            decoderCursor = sourceFrameAt(loopIn, format.sampleRate);
            converterCursor = loopIn;
            sourceEnded = false;
            converterFlushed = false;
            stretcherFlushed = false;
            return StretchBlockResult::LoopRestarted;
        }

        const uint64_t availableSamples = stretcher.numSamples();
        if (availableSamples > 0) {
            const double remainingSource = static_cast<double>(boundary) - sourceCursor;
            const auto maxSourceFrames = static_cast<std::size_t>(
                std::floor(remainingSource / tempoRate + 1.0e-9));
            const std::size_t wanted = std::min<std::size_t>(
                {kStretchedBlockFrames, static_cast<std::size_t>(availableSamples),
                 maxSourceFrames});
            if (wanted > 0) {
                const uint32_t received = stretcher.receiveSamples(
                    stretched, static_cast<uint32_t>(wanted));
                const double outputStart = sourceCursor;
                uint32_t discardFrames = 0;
                if (outputStart < static_cast<double>(trimUntil)) {
                    discardFrames = static_cast<uint32_t>(std::min<double>(
                        received, std::ceil((static_cast<double>(trimUntil) -
                                             outputStart) / tempoRate)));
                }
                const uint32_t keptFrames = received - discardFrames;
                if (keptFrames == 0) {
                    sourceCursor += static_cast<double>(received) * tempoRate;
                    continue;
                }
                for (uint32_t frame = 0; frame < received; ++frame) {
                    if (frame < discardFrames) continue;
                    for (std::size_t channel = 0; channel < 2; ++channel) {
                        output[(frame - discardFrames) * 2 + channel] =
                            stretchOutputSample(
                                stretched[frame * 2 + channel]);
                    }
                }
                outputFrames = keptFrames;
                sourceCursor += static_cast<double>(received) * tempoRate;
                return StretchBlockResult::Ready;
            }
            sourceCursor = static_cast<double>(boundary);
            continue;
        }

        const int availableBytes = SDL_AudioStreamAvailable(stream);
        if (availableBytes < 0) {
            error = std::string("AUDIO STREAM FAILED: ") + SDL_GetError();
            return StretchBlockResult::Failed;
        }
        if (availableBytes > 0 && converterCursor < boundary) {
            const uint64_t remaining = boundary - converterCursor;
            const std::size_t wantedFrames = static_cast<std::size_t>(
                std::min<uint64_t>(remaining, kInputBlockFrames));
            const int wantedBytes = static_cast<int>(
                wantedFrames * 2 * sizeof(int16_t));
            const int bytesRead = SDL_AudioStreamGet(
                stream, converted, std::min(availableBytes, wantedBytes));
            if (bytesRead < 0) {
                error = std::string("AUDIO STREAM READ FAILED: ") + SDL_GetError();
                return StretchBlockResult::Failed;
            }
            const std::size_t framesRead = static_cast<std::size_t>(bytesRead) /
                                           (2 * sizeof(int16_t));
            if (framesRead > 0) {
                for (std::size_t i = 0; i < framesRead * 2; ++i) {
                    stretched[i] = static_cast<float>(converted[i]) /
                                   32768.0f * kStretchInputGain;
                }
                stretcher.putSamples(stretched, static_cast<uint32_t>(framesRead));
                converterCursor += framesRead;
                continue;
            }
        }

        if (sourceEnded) {
            if (!converterFlushed) {
                if (SDL_AudioStreamFlush(stream) != 0) {
                    error = std::string("AUDIO STREAM FLUSH FAILED: ") + SDL_GetError();
                    return StretchBlockResult::Failed;
                }
                converterFlushed = true;
                continue;
            }
            if (!stretcherFlushed) {
                stretcher.flush();
                stretcherFlushed = true;
                continue;
            }
            if (stretcher.numSamples() == 0) {
                sourceCursor = static_cast<double>(boundary);
                continue;
            }
        }

        const uint64_t sourceBoundary = sourceFrameAt(boundary, format.sampleRate);
        if (decoderCursor >= sourceBoundary) {
            sourceEnded = true;
            continue;
        }
        const uint64_t requestFrames = std::min<uint64_t>(
            kInputBlockFrames, sourceBoundary - decoderCursor);
        std::string readError;
        const uint64_t framesRead = decoder.readFrames(input, requestFrames, readError);
        if (!readError.empty() || framesRead == 0) {
            const uint64_t skippedFrames = std::min<uint64_t>(
                kInputBlockFrames, sourceBoundary - decoderCursor);
            const uint64_t recoveryPosition = decoderCursor + skippedFrames;
            if (skippedFrames == 0 || !decoder.seek(recoveryPosition)) {
                error = readError.empty()
                    ? "AUDIO SOURCE READ FAILED"
                    : std::move(readError);
                return StretchBlockResult::Failed;
            }
            std::fill_n(input,
                        static_cast<std::size_t>(skippedFrames) * format.channels,
                        int16_t{0});
            const int silenceBytes = static_cast<int>(
                skippedFrames * format.channels * sizeof(int16_t));
            if (SDL_AudioStreamPut(stream, input, silenceBytes) != 0) {
                error = std::string("AUDIO STREAM RECOVERY FAILED: ") + SDL_GetError();
                return StretchBlockResult::Failed;
            }
            decoderCursor = recoveryPosition;
            if (decoderCursor >= sourceBoundary) sourceEnded = true;
            continue;
        }
        decoderCursor += framesRead;
        const int bytes = static_cast<int>(framesRead * format.channels *
                                           sizeof(int16_t));
        if (SDL_AudioStreamPut(stream, input, bytes) != 0) {
            error = std::string("AUDIO STREAM INPUT FAILED: ") + SDL_GetError();
            return StretchBlockResult::Failed;
        }
        if (decoderCursor >= sourceBoundary) sourceEnded = true;
    }
}

bool decodeWarmRegion(AudioEngine& audio, const std::filesystem::path& path,
                      uint64_t trackGeneration, std::size_t slot,
                      uint64_t targetFrame, const AudioFormat& format,
                      uint64_t totalOutputFrames, uint64_t cacheKey,
                      bool masterTempo, double tempoRate, std::string& error) {
    const uint64_t startFrame = targetFrame > kWarmBeforeFrames
        ? targetFrame - kWarmBeforeFrames
        : 0;
    const uint64_t endFrame = std::min<uint64_t>(
        totalOutputFrames, targetFrame + kWarmAfterFrames);
    if (startFrame >= endFrame) {
        error = "WARM BUFFER TARGET OUT OF RANGE";
        return false;
    }

    auto decoder = createAudioDecoder(path);
    if (!decoder || !decoder->open(path, error)) return false;
    const uint64_t sourceStart = sourceFrameAt(startFrame, format.sampleRate);
    if (!decoder->seek(sourceStart)) {
        error = "WARM BUFFER SEEK FAILED";
        return false;
    }

    SDL_AudioStream* stream = SDL_NewAudioStream(
        AUDIO_S16SYS, static_cast<Uint8>(format.channels),
        static_cast<int>(format.sampleRate), AUDIO_S16SYS, 2,
        static_cast<int>(kOutputRate));
    if (!stream) {
        error = std::string("WARM BUFFER CONVERTER FAILED: ") + SDL_GetError();
        return false;
    }

    if (masterTempo) {
        TimeStretcher stretcher;
        stretcher.setTempo(tempoRate);
        std::array<int16_t, kInputBlockFrames * 8> input{};
        std::array<int16_t, kInputBlockFrames * 2> converted{};
        std::array<float, kInputBlockFrames * 2> stretched{};
        std::array<int16_t, kStretchedBlockFrames * 2> output{};
        const uint64_t latencyFrames = stretchLatencyFrames(stretcher);
        const uint64_t decodeStart = startFrame > latencyFrames
            ? startFrame - latencyFrames
            : 0;
        const uint64_t decodeSourceStart = sourceFrameAt(decodeStart, format.sampleRate);
        if (!decoder->seek(decodeSourceStart)) {
            SDL_FreeAudioStream(stream);
            error = "WARM BUFFER SEEK FAILED";
            return false;
        }
        std::vector<int16_t> samples(std::min<std::size_t>(
            kWarmWindowFrames * 2,
            static_cast<std::size_t>(std::ceil(
                static_cast<double>(endFrame - startFrame) / tempoRate) + 2.0) * 2));
        double sourceCursor = static_cast<double>(decodeStart);
        uint64_t decoderCursor = decodeSourceStart;
        uint64_t converterCursor = decodeStart;
        uint64_t trimUntil = startFrame;
        bool sourceEnded = false;
        bool converterFlushed = false;
        bool stretcherFlushed = false;
        std::size_t filledFrames = 0;
        for (uint32_t passes = 0; filledFrames < samples.size() / 2; ++passes) {
            if (passes > kMaxLoopPasses) {
                SDL_FreeAudioStream(stream);
                error = "TRACK INVALID";
                return false;
            }
            std::size_t blockFrames = 0;
            const StretchBlockResult result = fillStretchedBlock(
                *decoder, stream, stretcher, format,
                0, endFrame, false, tempoRate,
                trimUntil,
                input.data(), converted.data(), stretched.data(), output.data(),
                sourceCursor, decoderCursor, converterCursor, sourceEnded,
                converterFlushed, stretcherFlushed, blockFrames, error);
            if (result == StretchBlockResult::Finished) break;
            if (result == StretchBlockResult::Failed) {
                SDL_FreeAudioStream(stream);
                return false;
            }
            if (result == StretchBlockResult::LoopRestarted) continue;
            std::memcpy(samples.data() + filledFrames * 2, output.data(),
                        blockFrames * 2 * sizeof(int16_t));
            filledFrames += blockFrames;
        }
        SDL_FreeAudioStream(stream);
        if (!error.empty()) return false;
        if (filledFrames == 0) {
            error = "WARM BUFFER EMPTY";
            return false;
        }
        if (!audio.publishWarmRegion(slot, trackGeneration, cacheKey, startFrame,
                                     samples.data(), filledFrames, tempoRate)) {
            error = "WARM BUFFER PUBLICATION FAILED";
            return false;
        }
        return true;
    }

    std::vector<int16_t> samples(static_cast<std::size_t>(endFrame - startFrame) * 2);
    std::array<int16_t, kInputBlockFrames * 8> input{};
    const uint64_t convertedStart = outputFrameCount(sourceStart, format.sampleRate);
    std::size_t discardFrames = static_cast<std::size_t>(
        startFrame > convertedStart ? startFrame - convertedStart : 0);
    std::size_t filledFrames = 0;
    bool sourceEnded = false;
    bool streamFlushed = false;

    for (uint32_t passes = 0; filledFrames < samples.size() / 2; ++passes) {
        if (passes > kMaxLoopPasses) {
            error = "TRACK INVALID";
            break;
        }
        const int availableBytes = SDL_AudioStreamAvailable(stream);
        if (availableBytes < 0) {
            error = std::string("WARM BUFFER STREAM FAILED: ") + SDL_GetError();
            break;
        }
        if (availableBytes > 0) {
            const std::size_t remaining = samples.size() / 2 - filledFrames;
            const std::size_t wantedFrames = discardFrames > 0
                ? std::min<std::size_t>(discardFrames, 2048)
                : std::min<std::size_t>(remaining, 2048);
            const int wantedBytes = static_cast<int>(wantedFrames * 2 * sizeof(int16_t));
            const int bytesToRead = std::min(availableBytes, wantedBytes);
            int16_t* destination = discardFrames > 0
                ? input.data()
                : samples.data() + filledFrames * 2;
            const int bytesRead = SDL_AudioStreamGet(stream, destination, bytesToRead);
            if (bytesRead < 0) {
                error = std::string("WARM BUFFER READ FAILED: ") + SDL_GetError();
                break;
            }
            const std::size_t framesRead = static_cast<std::size_t>(bytesRead) /
                                           (2 * sizeof(int16_t));
            if (discardFrames > 0) {
                discardFrames -= std::min(discardFrames, framesRead);
            } else {
                filledFrames += framesRead;
            }
            if (framesRead > 0) continue;
        }

        if (sourceEnded) {
            if (!streamFlushed) {
                if (SDL_AudioStreamFlush(stream) != 0) {
                    error = std::string("WARM BUFFER FLUSH FAILED: ") + SDL_GetError();
                    break;
                }
                streamFlushed = true;
                continue;
            }
            break;
        }

        std::string readError;
        const uint64_t framesRead = decoder->readFrames(input.data(), kInputBlockFrames,
                                                         readError);
        if (!readError.empty()) {
            error = std::move(readError);
            sourceEnded = true;
            continue;
        }
        if (framesRead == 0) {
            sourceEnded = true;
            continue;
        }
        const int bytes = static_cast<int>(framesRead * format.channels *
                                           sizeof(int16_t));
        if (SDL_AudioStreamPut(stream, input.data(), bytes) != 0) {
            error = std::string("WARM BUFFER INPUT FAILED: ") + SDL_GetError();
            break;
        }
    }

    SDL_FreeAudioStream(stream);
    if (!error.empty()) return false;
    if (filledFrames == 0) {
        error = "WARM BUFFER EMPTY";
        return false;
    }
    if (!audio.publishWarmRegion(slot, trackGeneration, cacheKey, startFrame,
                                 samples.data(), filledFrames)) {
        error = "WARM BUFFER PUBLICATION FAILED";
        return false;
    }
    return true;
}

} // namespace

DecodeThread::DecodeThread(AudioEngine& audio)
    : audio_(audio), waveformSnapshot_(kWaveformPoints) {
    pendingWarmTargets_.fill(UINT64_MAX);
}

DecodeThread::~DecodeThread() {
    stop();
}

bool DecodeThread::start(std::string& error) {
    std::lock_guard<std::mutex> lock(commandMutex_);
    if (started_) return true;
    stopping_ = false;
    try {
        thread_ = std::thread(&DecodeThread::run, this);
    } catch (const std::system_error& exception) {
        error = std::string("DECODE THREAD START FAILED: ") + exception.what();
        return false;
    }
    started_ = true;
    return true;
}

void DecodeThread::stop() {
    {
        std::lock_guard<std::mutex> lock(commandMutex_);
        if (!started_) return;
        stopping_ = true;
    }
    commandCondition_.notify_all();
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> lock(commandMutex_);
    started_ = false;
    pendingLoad_.reset();
}

bool DecodeThread::load(const std::filesystem::path& path, uint64_t& requestId) {
    {
        std::lock_guard<std::mutex> lock(commandMutex_);
        if (!started_ || stopping_) return false;
        requestId = ++nextLoadRequestId_;
        latestLoadRequestId_.store(requestId, std::memory_order_release);
        pendingLoad_ = LoadRequest{path, requestId};
    }
    commandCondition_.notify_one();
    return true;
}

void DecodeThread::setWarmTargets(
    const std::array<uint64_t, kWarmTargetCount>& targets) {
    {
        std::lock_guard<std::mutex> lock(commandMutex_);
        pendingWarmTargets_ = targets;
        ++warmTargetsRevision_;
    }
    commandCondition_.notify_one();
}

bool DecodeThread::takeResult(TrackLoadResult& result) {
    std::lock_guard<std::mutex> lock(resultMutex_);
    if (results_.empty()) return false;
    result = std::move(results_.front());
    results_.pop_front();
    return true;
}

bool DecodeThread::takeWaveform(std::vector<WavePoint>& waveform) {
    std::lock_guard<std::mutex> lock(waveformMutex_);
    if (waveformRevision_ == deliveredWaveformRevision_) return false;
    waveform = waveformSnapshot_;
    deliveredWaveformRevision_ = waveformRevision_;
    return true;
}

void DecodeThread::publishResult(TrackLoadResult result) {
    std::lock_guard<std::mutex> lock(resultMutex_);
    results_.push_back(std::move(result));
}

void DecodeThread::resetWaveform() {
    waveformSums_.fill(0.0);
    waveformCounts_.fill(0);
    waveformPeaks_.fill(0.0f);
    std::lock_guard<std::mutex> lock(waveformMutex_);
    waveformSnapshot_.assign(kWaveformPoints, {});
    ++waveformRevision_;
}

void DecodeThread::addWaveformFrames(const int16_t* samples, std::size_t frames,
                                    uint64_t startFrame, uint64_t totalFrames) {
    if (!samples || !frames || !totalFrames) return;
    std::array<bool, kWaveformPoints> changed{};
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const uint64_t trackFrame = startFrame + frame;
        const std::size_t index = static_cast<std::size_t>(
            std::min<uint64_t>(kWaveformPoints - 1,
                               trackFrame * kWaveformPoints / totalFrames));
        const float left = std::abs(static_cast<float>(samples[frame * 2])) / 32768.0f;
        const float right = std::abs(static_cast<float>(samples[frame * 2 + 1])) / 32768.0f;
        const float value = std::max(left, right);
        waveformSums_[index] += value;
        ++waveformCounts_[index];
        waveformPeaks_[index] = std::max(waveformPeaks_[index], value);
        changed[index] = true;
    }

    if (std::none_of(changed.begin(), changed.end(), [](bool value) { return value; })) return;
    std::lock_guard<std::mutex> lock(waveformMutex_);
    for (std::size_t i = 0; i < kWaveformPoints; ++i) {
        if (!changed[i] || waveformCounts_[i] == 0) continue;
        const float mean = static_cast<float>(waveformSums_[i] /
                                              static_cast<double>(waveformCounts_[i]));
        const float peak = waveformPeaks_[i];
        waveformSnapshot_[i] = {std::min(1.0f, mean * 1.8f),
                                std::min(1.0f, peak * 0.9f),
                                std::min(1.0f, std::max(0.06f, peak * 0.32f))};
    }
    ++waveformRevision_;
}

void DecodeThread::run() {
    std::unique_ptr<AudioDecoder> decoder;
    SDL_AudioStream* stream = nullptr;
    TimeStretcher stretcher;
    std::array<int16_t, kInputBlockFrames * 8> input{};
    std::array<int16_t, kInputBlockFrames * 2> converted{};
    std::array<float, kInputBlockFrames * 2> stretched{};
    std::array<int16_t, kAudioBlockFrames * 2> output{};
    AudioFormat format{};
    uint64_t activeGeneration = 0;
    uint64_t activeTrackGeneration = 0;
    uint64_t totalOutputFrames = 0;
    uint64_t outputCursor = 0;
    uint64_t decoderFrameCursor = 0;
    double stretchSourceCursor = 0.0;
    uint64_t stretchTrimUntil = 0;
    uint64_t stretchDecoderCursor = 0;
    uint64_t stretchConverterCursor = 0;
    std::filesystem::path activePath;
    std::array<uint64_t, kWarmTargetCount> warmTargets{};
    std::array<uint64_t, kWarmTargetCount> cachedWarmPositions{};
    std::array<uint64_t, kWarmTargetCount> failedWarmPositions{};
    std::size_t overflowWarmOwnerIndex = kWarmTargetCount;
    warmTargets.fill(UINT64_MAX);
    cachedWarmPositions.fill(UINT64_MAX);
    failedWarmPositions.fill(UINT64_MAX);
    overflowWarmOwnerIndex = kWarmTargetCount;
    uint64_t observedWarmRevision = UINT64_MAX;
    uint64_t cachedWarmKey = UINT64_MAX;
    double activeStretchRate = 1.0;
    bool activeMasterTempo = false;
    bool stretchSourceEnded = false;
    bool stretchConverterFlushed = false;
    bool stretchFlushed = false;
    bool sourceEnded = false;
    bool streamFlushed = false;

    const auto releaseStream = [&stream] {
        if (stream) {
            SDL_FreeAudioStream(stream);
            stream = nullptr;
        }
    };

    // Phase 0 measurement: one PERF line every few seconds to SDL_Log
    // and to perf.log next to the session file (BRICKDJP_PERF_LOG
    // overrides the path, "off" disables the file).
    PerfWindow perf;
    perf.reset(std::chrono::steady_clock::now(), audio_.underrunCount());
    const auto flushPerf = [&](bool force) {
        const auto now = std::chrono::steady_clock::now();
        if (!force && perf.wallSeconds(now) < 5.0) return;
        if (perf.active()) {
            PerfContext context;
            context.masterTempo = activeMasterTempo;
            context.tempoRate = activeMasterTempo ? activeStretchRate
                                                  : audio_.tempoRate();
            context.sourceRate = format.sampleRate;
            context.ringBlocksNow = audio_.ringAvailableBlocks();
            context.underrunsNow = audio_.underrunCount();
            const std::string line = formatPerfLine(perf, context, now);
            SDL_Log("%s", line.c_str());
            const char* overridePath = std::getenv("BRICKDJP_PERF_LOG");
            if (!overridePath || std::strcmp(overridePath, "off") != 0) {
                std::filesystem::path path;
                if (overridePath) {
                    path = overridePath;
                } else if (const char* stateHome =
                               std::getenv("XDG_STATE_HOME");
                           stateHome && *stateHome) {
                    path = std::filesystem::path(stateHome) / "brickdjp" /
                           "perf.log";
                } else if (const char* home = std::getenv("HOME");
                           home && *home) {
                    path = std::filesystem::path(home) / ".local" / "state" /
                           "brickdjp" / "perf.log";
                } else {
                    path = "brickdjp-perf.log";
                }
                std::error_code ec;
                std::filesystem::create_directories(path.parent_path(), ec);
                if (std::FILE* file =
                        std::fopen(path.string().c_str(), "a")) {
                    std::fprintf(file, "%s\n", line.c_str());
                    std::fclose(file);
                }
            }
        }
        perf.reset(now, audio_.underrunCount());
    };

    while (true) {
        std::optional<LoadRequest> request;
        std::array<uint64_t, kWarmTargetCount> requestedWarmTargets{};
        uint64_t requestedWarmRevision = 0;
        {
            std::lock_guard<std::mutex> lock(commandMutex_);
            if (stopping_) break;
            if (pendingLoad_) {
                request = std::move(pendingLoad_);
                pendingLoad_.reset();
            }
            requestedWarmTargets = pendingWarmTargets_;
            requestedWarmRevision = warmTargetsRevision_;
        }

        if (decoder) perf.sampleRing(audio_.ringAvailableBlocks());
        flushPerf(false);

        if (requestedWarmRevision != observedWarmRevision) {
            warmTargets = requestedWarmTargets;
            observedWarmRevision = requestedWarmRevision;
            failedWarmPositions.fill(UINT64_MAX);
        }

        if (request) {
            TrackLoadResult result{};
            const auto loadStarted = std::chrono::steady_clock::now();
            const auto logStage = [&](const char* stage) {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - loadStarted).count();
                SDL_Log("LOAD: %s elapsed=%lld ms rss=%llu kB", stage,
                        static_cast<long long>(elapsed),
                        static_cast<unsigned long long>(readMemoryStatus().rssKiB));
            };
            result.requestId = request->requestId;
            result.generation = audio_.generation();
            result.format = audioFormatName(request->path);
            SDL_Log("LOAD: request id=%llu format=%s file=%s",
                    static_cast<unsigned long long>(request->requestId),
                    result.format.c_str(), request->path.u8string().c_str());
            std::unique_ptr<AudioDecoder> candidate = createAudioDecoder(request->path);
            // Nothing is replaced before every step below has passed, so a failed
            // load leaves the playing track, its waveform and its state untouched.
            const auto failLoad = [&](const std::string& reason) {
                result.error = reason;
                SDL_Log("LOAD: FAILED reason=\"%s\" %s", reason.c_str(),
                        candidate ? candidate->describe().c_str() : "no decoder");
                publishResult(std::move(result));
            };
            if (!candidate || !candidate->open(request->path, result.error)) {
                failLoad(result.error.empty() ? std::string("UNSUPPORTED AUDIO FORMAT")
                                              : result.error);
                continue;
            }
            logStage("open");
            SDL_Log("LOAD: open ok %s", candidate->describe().c_str());

            const AudioFormat candidateFormat = candidate->format();
            if (!isValidAudioFormat(candidateFormat.sampleRate, candidateFormat.channels,
                                    candidateFormat.frames)) {
                failLoad("TRACK INVALID");
                continue;
            }
            if (wouldExceedResidentLimit(kLoadReserveBytes)) {
                const MemoryStatus status = readMemoryStatus();
                SDL_Log("LOAD ABORTED: RSS %llu KiB + reserve %llu KiB exceeds %llu KiB",
                        static_cast<unsigned long long>(status.rssKiB),
                        static_cast<unsigned long long>(kLoadReserveBytes / 1024),
                        static_cast<unsigned long long>(kResidentLimitBytes / 1024));
                failLoad("NOT ENOUGH MEMORY TO LOAD TRACK");
                continue;
            }
            logStage("probe");
            {
                // Prove the candidate decodes and seeks before anything is replaced.
                const uint64_t wanted = std::min<uint64_t>(kInputBlockFrames,
                                                           candidateFormat.frames);
                std::string probeError;
                bool playable =
                    candidate->readFrames(input.data(), wanted, probeError) > 0 &&
                    probeError.empty();
                if (!playable) {
                    const uint64_t middle = candidateFormat.frames / 2;
                    std::string middleError;
                    playable = candidate->seek(middle) &&
                        candidate->readFrames(input.data(),
                            std::min<uint64_t>(wanted, candidateFormat.frames - middle),
                            middleError) > 0 &&
                        middleError.empty();
                }
                if (!playable || !candidate->seek(0)) {
                    failLoad(result.format + ": DECODE FAILED");
                    continue;
                }
            }
            logStage("probe-decode");
            SDL_AudioStream* candidateStream = SDL_NewAudioStream(
                AUDIO_S16SYS, static_cast<Uint8>(candidateFormat.channels),
                static_cast<int>(candidateFormat.sampleRate), AUDIO_S16SYS, 2,
                static_cast<int>(kOutputRate));
            if (!candidateStream) {
                failLoad(std::string("AUDIO CONVERTER INIT FAILED: ") + SDL_GetError());
                continue;
            }

            {
                std::lock_guard<std::mutex> lock(commandMutex_);
                if (stopping_ ||
                    latestLoadRequestId_.load(std::memory_order_acquire) !=
                        request->requestId) {
                    SDL_FreeAudioStream(candidateStream);
                    continue;
                }
                activeGeneration = audio_.beginTrackLoad();
                pendingWarmTargets_.fill(UINT64_MAX);
                pendingWarmTargets_[0] = 0;
                ++warmTargetsRevision_;
            }

            logStage("decode-start");
            releaseStream();
            decoder = std::move(candidate);
            stream = candidateStream;
            activePath = request->path;
            format = candidateFormat;
            totalOutputFrames = outputFrameCount(format.frames, format.sampleRate);
            activeTrackGeneration = audio_.trackGeneration();
            cachedWarmPositions.fill(UINT64_MAX);
            failedWarmPositions.fill(UINT64_MAX);
            activeMasterTempo = audio_.masterTempoEnabled();
            activeStretchRate = audio_.tempoRate();
            stretcher.clear();
            stretcher.setTempo(activeStretchRate);
            outputCursor = 0;
            decoderFrameCursor = 0;
            stretchSourceCursor = 0.0;
            stretchTrimUntil = 0;
            stretchDecoderCursor = 0;
            stretchConverterCursor = 0;
            stretchSourceEnded = false;
            stretchConverterFlushed = false;
            stretchFlushed = false;
            cachedWarmKey = audio_.warmCacheKey();
            sourceEnded = false;
            streamFlushed = false;
            audio_.publishTrackInfo(activeGeneration, totalOutputFrames,
                                    static_cast<int>(format.sampleRate));
            resetWaveform();
            logStage("waveform");
            logStage("beatgrid");
            result.frames = totalOutputFrames;
            result.sourceRate = static_cast<int>(format.sampleRate);
            result.generation = activeGeneration;
            publishResult(std::move(result));
            logStage("done");
        } else if (decoder && audio_.generation() != activeGeneration) {
            activeGeneration = audio_.generation();
            const uint64_t requested = std::min(audio_.requestedFrame(),
                totalOutputFrames ? totalOutputFrames - 1 : 0);
            activeMasterTempo = audio_.masterTempoEnabled();
            activeStretchRate = audio_.tempoRate();
            stretcher.clear();
            stretcher.setTempo(activeStretchRate);
            uint64_t decodeStart = requested;
            uint64_t trimUntil = requested;
            if (audio_.warmPlaybackGeneration() == activeGeneration) {
                decodeStart = std::min(audio_.warmPlaybackEnd(), totalOutputFrames);
                trimUntil = decodeStart;
            } else if (activeMasterTempo) {
                const uint64_t latencyFrames = stretchLatencyFrames(stretcher);
                decodeStart = requested > latencyFrames
                    ? requested - latencyFrames
                    : 0;
            }
            if (!decoder->seek(sourceFrameAt(decodeStart, format.sampleRate))) {
                TrackLoadResult result{};
                result.generation = activeGeneration;
                result.format = "AUDIO";
                result.error = "AUDIO SEEK FAILED";
                audio_.markEndOfStream(activeGeneration, audio_.position());
                publishResult(std::move(result));
                continue;
            }
            SDL_AudioStreamClear(stream);
            outputCursor = decodeStart;
            stretchSourceCursor = static_cast<double>(decodeStart);
            stretchTrimUntil = trimUntil;
            stretchDecoderCursor = sourceFrameAt(decodeStart, format.sampleRate);
            decoderFrameCursor = stretchDecoderCursor;
            stretchConverterCursor = decodeStart;
            stretchSourceEnded = false;
            stretchConverterFlushed = false;
            stretchFlushed = false;
            const uint64_t currentWarmKey = audio_.warmCacheKey();
            if (currentWarmKey != cachedWarmKey) {
                cachedWarmKey = currentWarmKey;
                cachedWarmPositions.fill(UINT64_MAX);
                failedWarmPositions.fill(UINT64_MAX);
                overflowWarmOwnerIndex = kWarmTargetCount;
            }
            sourceEnded = false;
            streamFlushed = false;
            audio_.publishTrackInfo(activeGeneration, totalOutputFrames,
                                    static_cast<int>(format.sampleRate));
            audio_.markEndOfStream(UINT64_MAX);
        }

        // Warm renders are expensive (about 750 ms each with Master
        // Tempo on device) and block ring refill while they run, so
        // render at most one per loop iteration and only while the
        // ring holds at least ~22 s of audio. Phase 0 logs showed
        // underruns clustering in warm bursts, not steady playback.
        if (decoder && stream &&
            (audio_.ringAvailableBlocks() >= 1024 ||
             audio_.streamEnded(activeGeneration))) {
            bool renderedWarm = false;
            for (std::size_t i = 0; i < warmTargets.size() && !renderedWarm; ++i) {
                const uint64_t target = warmTargets[i];
                if (target == UINT64_MAX) {
                    audio_.clearWarmRegion(i);
                    if (overflowWarmOwnerIndex == i) {
                        audio_.clearWarmRegion(kWarmTargetCount);
                        overflowWarmOwnerIndex = kWarmTargetCount;
                    }
                    cachedWarmPositions[i] = UINT64_MAX;
                    failedWarmPositions[i] = UINT64_MAX;
                    continue;
                }
                if (target >= totalOutputFrames ||
                    target == cachedWarmPositions[i] ||
                    target == failedWarmPositions[i]) {
                    continue;
                }

                std::size_t cacheSlot = i;
                if (!audio_.warmRegionWritable(cacheSlot)) {
                    cacheSlot = kWarmTargetCount;
                    if (!audio_.warmRegionWritable(cacheSlot)) continue;
                }
                std::string warmError;
                const auto warmStarted = std::chrono::steady_clock::now();
                const bool warmOk = decodeWarmRegion(audio_, activePath, activeTrackGeneration,
                                     cacheSlot,
                                     target, format, totalOutputFrames,
                                     audio_.warmCacheKey(), audio_.masterTempoEnabled(),
                                     audio_.tempoRate(), warmError);
                perf.addWarm(std::chrono::steady_clock::now() - warmStarted);
                renderedWarm = true;
                if (warmOk) {
                    if (cacheSlot == kWarmTargetCount) {
                        if (overflowWarmOwnerIndex != kWarmTargetCount &&
                            overflowWarmOwnerIndex != i) {
                            cachedWarmPositions[overflowWarmOwnerIndex] = UINT64_MAX;
                        }
                        overflowWarmOwnerIndex = i;
                    }
                    cachedWarmPositions[i] = target;
                    continue;
                }
                if (activeTrackGeneration == audio_.trackGeneration()) {
                    failedWarmPositions[i] = target;
                    if (!warmError.empty()) {
                        SDL_Log("WARM BUFFER FAILED: %s", warmError.c_str());
                    }
                }
                continue;
            }
        }

        if (!decoder || !stream) {
            std::unique_lock<std::mutex> lock(commandMutex_);
            commandCondition_.wait_for(lock, std::chrono::milliseconds(20),
                                       [this] { return stopping_ || pendingLoad_.has_value(); });
            continue;
        }

        if (audio_.generation() != activeGeneration ||
            audio_.ringAvailableBlocks() >= kAudioRingBlocks) {
            std::unique_lock<std::mutex> lock(commandMutex_);
            commandCondition_.wait_for(lock, std::chrono::milliseconds(2),
                                       [this] { return stopping_ || pendingLoad_.has_value(); });
            continue;
        }

        if (audio_.streamEnded(activeGeneration)) {
            std::unique_lock<std::mutex> lock(commandMutex_);
            commandCondition_.wait_for(lock, std::chrono::milliseconds(2),
                                       [this] { return stopping_ || pendingLoad_.has_value(); });
            continue;
        }

        if (activeMasterTempo) {
            const bool looping = audio_.loopEnabled() &&
                audio_.loopOut() > audio_.loopIn() &&
                audio_.loopIn() < totalOutputFrames;
            const uint64_t boundary = looping
                ? std::min(audio_.loopOut(), totalOutputFrames)
                : totalOutputFrames;
            std::size_t filledFrames = 0;
            std::string stretchError;
            const auto stretchStarted = std::chrono::steady_clock::now();
            const StretchBlockResult result = fillStretchedBlock(
                *decoder, stream, stretcher, format, audio_.loopIn(), boundary,
                looping, activeStretchRate, stretchTrimUntil,
                input.data(), converted.data(),
                stretched.data(), output.data(), stretchSourceCursor,
                stretchDecoderCursor, stretchConverterCursor,
                stretchSourceEnded, stretchConverterFlushed, stretchFlushed,
                filledFrames, stretchError);
            perf.addBusy(std::chrono::steady_clock::now() - stretchStarted,
                         filledFrames);
            if (audio_.generation() != activeGeneration) continue;
            if (result == StretchBlockResult::Failed) {
                TrackLoadResult resultInfo{};
                resultInfo.generation = activeGeneration;
                resultInfo.format = "AUDIO";
                resultInfo.error = std::move(stretchError);
                publishResult(std::move(resultInfo));
                audio_.markEndOfStream(
                    activeGeneration,
                    static_cast<uint64_t>(std::clamp(
                        stretchSourceCursor, 0.0,
                        static_cast<double>(totalOutputFrames))));
                continue;
            }
            if (result == StretchBlockResult::Finished) {
                audio_.markEndOfStream(activeGeneration, totalOutputFrames);
                continue;
            }
            if (result == StretchBlockResult::LoopRestarted) continue;
            const uint64_t blockStartFrame = static_cast<uint64_t>(stretchSourceCursor -
                static_cast<double>(filledFrames) * activeStretchRate);
            if (filledFrames > 0 &&
                audio_.pushDecodedBlock(activeGeneration, blockStartFrame,
                                        output.data(), filledFrames,
                                        activeStretchRate)) {
                addWaveformFrames(output.data(), filledFrames, blockStartFrame,
                                  totalOutputFrames);
            }
            continue;
        }

        uint64_t blockStartFrame = outputCursor;
        std::size_t filledFrames = 0;
        std::string decodeError;
        const auto decodeStarted = std::chrono::steady_clock::now();
        uint32_t blockPasses = 0;
        while (filledFrames < kAudioBlockFrames &&
               audio_.generation() == activeGeneration) {
            if (++blockPasses > kMaxLoopPasses) {
                decodeError = "TRACK INVALID";
                break;
            }
            const bool looping = audio_.loopEnabled() &&
                audio_.loopOut() > audio_.loopIn() &&
                audio_.loopIn() < totalOutputFrames;
            const uint64_t loopEnd = looping
                ? std::min(audio_.loopOut(), totalOutputFrames)
                : totalOutputFrames;
            if (looping && outputCursor >= loopEnd) {
                if (filledFrames > 0) break;
                if (!decoder->seek(sourceFrameAt(audio_.loopIn(), format.sampleRate))) {
                    decodeError = "LOOP SEEK FAILED";
                    break;
                }
                SDL_AudioStreamClear(stream);
                outputCursor = audio_.loopIn();
                blockStartFrame = outputCursor;
                decoderFrameCursor = sourceFrameAt(outputCursor, format.sampleRate);
                sourceEnded = false;
                streamFlushed = false;
                continue;
            }
            if (!looping && outputCursor >= totalOutputFrames) {
                sourceEnded = true;
                streamFlushed = true;
                SDL_AudioStreamClear(stream);
                break;
            }

            std::size_t requestedFrames = kAudioBlockFrames - filledFrames;
            if (looping) {
                requestedFrames = static_cast<std::size_t>(std::min<uint64_t>(
                    requestedFrames, loopEnd - outputCursor));
            } else {
                requestedFrames = static_cast<std::size_t>(std::min<uint64_t>(
                    requestedFrames, totalOutputFrames - outputCursor));
            }
            if (requestedFrames == 0) break;

            const int availableBytes = SDL_AudioStreamAvailable(stream);
            if (availableBytes < 0) {
                decodeError = std::string("AUDIO STREAM FAILED: ") + SDL_GetError();
                break;
            }
            if (availableBytes > 0) {
                const int requestedBytes = static_cast<int>(requestedFrames * 2 * sizeof(int16_t));
                const int bytesToRead = std::min(availableBytes, requestedBytes);
                const int bytesRead = SDL_AudioStreamGet(
                    stream, output.data() + filledFrames * 2, bytesToRead);
                if (bytesRead < 0) {
                    decodeError = std::string("AUDIO STREAM FAILED: ") + SDL_GetError();
                    break;
                }
                const std::size_t framesRead = static_cast<std::size_t>(bytesRead) /
                                              (2 * sizeof(int16_t));
                filledFrames += framesRead;
                outputCursor += framesRead;
                if (framesRead > 0) continue;
            }

            if (sourceEnded) {
                if (!streamFlushed) {
                    if (SDL_AudioStreamFlush(stream) != 0) {
                        decodeError = std::string("AUDIO STREAM FLUSH FAILED: ") + SDL_GetError();
                        break;
                    }
                    streamFlushed = true;
                    continue;
                }
                break;
            }

            const uint64_t sourceBoundary = looping
                ? sourceFrameAt(loopEnd, format.sampleRate)
                : format.frames;
            if (decoderFrameCursor >= sourceBoundary) {
                sourceEnded = true;
                continue;
            }
            const uint64_t requestedSourceFrames = std::min<uint64_t>(
                kInputBlockFrames, sourceBoundary - decoderFrameCursor);
            std::string readError;
            const uint64_t framesRead = decoder->readFrames(
                input.data(), requestedSourceFrames, readError);
            if (!readError.empty() || framesRead == 0) {
                const uint64_t skippedFrames = std::min<uint64_t>(
                    kInputBlockFrames, sourceBoundary - decoderFrameCursor);
                const uint64_t recoveryPosition = decoderFrameCursor + skippedFrames;
                if (skippedFrames == 0 || !decoder->seek(recoveryPosition)) {
                    decodeError = readError.empty()
                        ? "AUDIO SOURCE READ FAILED"
                        : std::move(readError);
                    sourceEnded = true;
                    continue;
                }
                std::fill_n(input.data(),
                            static_cast<std::size_t>(skippedFrames) * format.channels,
                            int16_t{0});
                const int silenceBytes = static_cast<int>(
                    skippedFrames * format.channels * sizeof(int16_t));
                if (SDL_AudioStreamPut(stream, input.data(), silenceBytes) != 0) {
                    decodeError = std::string("AUDIO STREAM RECOVERY FAILED: ") +
                                  SDL_GetError();
                    sourceEnded = true;
                    continue;
                }
                decoderFrameCursor = recoveryPosition;
                continue;
            }
            decoderFrameCursor += framesRead;
            const int bytes = static_cast<int>(framesRead * format.channels *
                                               sizeof(int16_t));
            if (SDL_AudioStreamPut(stream, input.data(), bytes) != 0) {
                decodeError = std::string("AUDIO STREAM INPUT FAILED: ") + SDL_GetError();
                sourceEnded = true;
            }
        }

        perf.addBusy(std::chrono::steady_clock::now() - decodeStarted,
                     filledFrames);
        if (audio_.generation() != activeGeneration) continue;
        if (!decodeError.empty()) {
            TrackLoadResult result{};
            result.generation = activeGeneration;
            result.format = "AUDIO";
            result.error = std::move(decodeError);
            publishResult(std::move(result));
            sourceEnded = true;
            streamFlushed = false;
        }

        if (filledFrames > 0) {
            if (audio_.pushDecodedBlock(activeGeneration, blockStartFrame,
                                        output.data(), filledFrames)) {
                addWaveformFrames(output.data(), filledFrames, blockStartFrame,
                                  totalOutputFrames);
            }
            continue;
        }

        const int remainingBytes = SDL_AudioStreamAvailable(stream);
        if (sourceEnded && streamFlushed && remainingBytes == 0) {
            const bool looping = audio_.loopEnabled() &&
                audio_.loopOut() > audio_.loopIn() &&
                audio_.loopIn() < totalOutputFrames;
            if (looping && audio_.loopOut() >= totalOutputFrames) {
                if (decoder->seek(sourceFrameAt(audio_.loopIn(), format.sampleRate))) {
                    SDL_AudioStreamClear(stream);
                    outputCursor = audio_.loopIn();
                    decoderFrameCursor = sourceFrameAt(outputCursor, format.sampleRate);
                    sourceEnded = false;
                    streamFlushed = false;
                    continue;
                }
                TrackLoadResult result{};
                result.generation = activeGeneration;
                result.format = "AUDIO";
                result.error = "LOOP SEEK FAILED";
                publishResult(std::move(result));
            }
            audio_.markEndOfStream(activeGeneration, outputCursor);
        } else if (sourceEnded && !streamFlushed) {
            if (SDL_AudioStreamFlush(stream) == 0) streamFlushed = true;
        }
    }

    flushPerf(true);
    releaseStream();
}

} // namespace brickdjp
