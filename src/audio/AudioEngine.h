#pragma once

#include "core/AudioCommand.h"
#include "core/SpscQueue.h"
#include "audio/AudioRingBuffer.h"
#include "audio/ParametricEq.h"
#include "audio/TestSignal.h"
#include "audio/WarmAudioCache.h"

#include <SDL.h>

#include <atomic>
#include <array>
#include <cstdint>
#include <string>

namespace brickdjp {

struct UnderrunRecord {
    uint64_t sequence = 0;
    uint64_t position = 0;
    uint32_t silentFrames = 0;
};

class AudioEngine {
public:
    bool open(std::string& error);
    void close();

    uint64_t beginTrackLoad() noexcept;
    void publishTrackInfo(uint64_t generation, uint64_t frames, int sourceRate) noexcept;
    bool pushDecodedBlock(uint64_t generation, uint64_t startFrame,
                          const int16_t* samples, std::size_t frames,
                          double sourceStep = 1.0) noexcept;
    uint64_t ringAvailableBlocks() const noexcept;
    uint64_t truncateRing(uint64_t keepBlocks) noexcept;
    void markEndOfStream(uint64_t generation,
                         uint64_t terminalFrame = UINT64_MAX) noexcept;
    bool streamEnded(uint64_t generation) const noexcept;
    uint64_t generation() const noexcept;
    uint64_t trackGeneration() const noexcept;
    uint64_t requestedFrame() const noexcept;
    uint64_t loopIn() const noexcept;
    uint64_t loopOut() const noexcept;
    bool loopEnabled() const noexcept;
    bool publishWarmRegion(std::size_t index, uint64_t trackGeneration,
                           uint64_t cacheKey, uint64_t startFrame,
                           const int16_t* samples, std::size_t frames,
                           double sourceStep = 1.0) noexcept;
    bool warmCacheContains(uint64_t frame) const noexcept;
    bool warmRegionWritable(std::size_t index) const noexcept;
    void clearWarmRegion(std::size_t index) noexcept;
    uint64_t warmPlaybackGeneration() const noexcept;
    uint64_t warmPlaybackEnd() const noexcept;
    uint64_t warmHitCount() const noexcept;
    uint64_t warmCacheKey() const noexcept;

    bool play();
    bool pause();
    bool seek(uint64_t frame, bool playAfterSeek);
    bool setRate(float rate, bool masterTempo = false, float stretchRate = 1.0f);
    bool masterTempoEnabled() const noexcept;
    float tempoRate() const noexcept;
    void setPitchSemitones(double semitones) noexcept;
    double pitchSemitones() const noexcept;
    void setMultiResStretch(bool enabled) noexcept;
    bool multiResStretch() const noexcept;
    bool setLoop(uint64_t loopIn, uint64_t loopOut, bool active);

    uint64_t position() const noexcept;
    uint64_t frames() const noexcept;
    bool playing() const noexcept;
    bool loopActive() const noexcept;
    uint64_t underrunCount() const noexcept;
    std::size_t readUnderrunLog(UnderrunRecord* records, std::size_t capacity,
                                uint64_t& nextSequence) const noexcept;
    bool adaptBufferAfterUnderrun(std::string& error);
    void setEqSettings(const EqSettings& settings) noexcept;
    // 0 = off, 1 = low (about -89 dBFS RMS), 2 = high (about -76 dBFS RMS)
    void setDacKeepAlive(int level) noexcept;
    // Momentary beat click for grid checking; only while held.
    void setBeatClick(bool enabled, double bpm, double phaseFrames) noexcept {
        clickBpm_.store(bpm, std::memory_order_relaxed);
        clickPhase_.store(phaseFrames, std::memory_order_relaxed);
        clickEnabled_.store(enabled, std::memory_order_relaxed);
    }
    int dacKeepAlive() const noexcept;
    void setTestSignalSettings(const TestSignalSettings& settings) noexcept;
    bool testSignalActive() const noexcept;
    float testSignalRemainingSeconds() const noexcept;
    float testSignalFrequency() const noexcept;
    float outputPeak() const noexcept;
    float limiterReductionDb() const noexcept;
    bool audioThreadPriorityAttempted() const noexcept;
    bool audioThreadPriorityEnabled() const noexcept;

private:
    friend struct AudioEngineTestAccess;
    static void audioCallback(void* userdata, Uint8* output, int length) noexcept;
    void render(Uint8* output, int length) noexcept;
    void smoothTransition(int16_t* output, std::size_t frames) noexcept;
    void applyPendingOutputSettings() noexcept;
    void processOutput(int16_t* output, std::size_t frames) noexcept;
    void processOutput32(const int16_t* input, int32_t* output,
                         std::size_t frames) noexcept;
    void finishOutput() noexcept;
    bool output32_ = false;
    std::array<int16_t, 4096 * 2> scratch16_{};
    bool post(const AudioCommand& command) noexcept;
    const AudioBlock* currentBlock() noexcept;
    std::size_t advanceSourceFrames(std::size_t frames) noexcept;
    void recordUnderrun(uint32_t silentFrames) noexcept;

    SDL_AudioDeviceID device_ = 0;
    SpscQueue<AudioCommand, 128> commands_;
    AudioRingBuffer ring_;
    WarmAudioCache warmCache_;
    ParametricEqProcessor eq_;
    TestSignalGenerator testSignal_;
    EqSettings pendingEq_{};
    TestSignalSettings pendingTest_{};
    std::atomic<uint64_t> eqSequence_{0};
    std::atomic<uint64_t> testSequence_{0};
    uint64_t appliedEqSequence_ = 0;
    uint64_t appliedTestSequence_ = 0;
    std::atomic<bool> testActiveSnapshot_{false};
    std::atomic<float> testRemainingSnapshot_{60.0f};
    std::atomic<float> testFrequencySnapshot_{1000.0f};
    std::atomic<float> outputPeakSnapshot_{0.0f};
    std::atomic<float> limiterReductionSnapshot_{0.0f};
    std::atomic<int> dacKeepAlive_{0};
    std::atomic<bool> clickEnabled_{false};
    std::atomic<double> clickBpm_{0.0};
    std::atomic<double> clickPhase_{0.0};
    int clickRemaining_ = 0;
    int64_t lastClickBeat_ = -1;
    uint32_t keepAliveNoiseState_ = 0x9e3779b9U;
    std::size_t blockOffset_ = 0;
    std::size_t pendingAdvance_ = 0;
    std::size_t activeWarmSlot_ = kWarmCacheSlotCount;
    double warmOffset_ = 0.0;
    WarmWindow activeWarmWindow_{};
    double phase_ = 0.0;
    // Last consumed ring frames, for sinc taps before the current block.
    std::array<int16_t, 64 * 2> rateHistory_{};
    std::size_t rateHistoryCount_ = 0;
    uint64_t fadeInFrames_ = 0;
    std::array<int16_t, 2> lastOutput_{};
    std::array<int16_t, 2> transitionFrom_{};
    bool awaitingAudio_ = false;
    uint64_t renderGeneration_ = 0;
    float rate_ = 1.0f;
    float tempoRate_ = 1.0f;
    bool masterTempo_ = false;
    bool playing_ = false;

    std::atomic<uint64_t> positionSnapshot_{0};
    std::atomic<uint64_t> framesSnapshot_{0};
    std::atomic<int> sourceRateSnapshot_{0};
    std::atomic<uint64_t> generation_{0};
    std::atomic<uint64_t> trackGeneration_{0};
    std::atomic<uint64_t> requestedFrame_{0};
    std::atomic<bool> seekPlaying_{false};
    std::atomic<uint64_t> loopIn_{0};
    std::atomic<uint64_t> loopOut_{0};
    std::atomic<bool> loopActiveRequested_{false};
    std::atomic<uint64_t> eofGeneration_{UINT64_MAX};
    std::atomic<uint64_t> eofFrame_{UINT64_MAX};
    std::atomic<uint64_t> warmPlaybackGeneration_{0};
    std::atomic<uint64_t> warmPlaybackEnd_{0};
    std::atomic<float> tempoRateSnapshot_{1.0f};
    std::atomic<bool> masterTempoSnapshot_{false};
    std::atomic<double> pitchSemitonesSnapshot_{0.0};
    std::atomic<bool> multiResStretchSnapshot_{false};
    std::atomic<bool> playingRequested_{false};
    std::atomic<uint64_t> underrunCount_{0};
    std::atomic<bool> bufferIncreaseAttempted_{false};
    std::atomic<bool> audioThreadPriorityAttempted_{false};
    std::atomic<bool> audioThreadPriorityResultReady_{false};
    std::atomic<bool> audioThreadPriorityEnabled_{false};
    std::atomic<uint64_t> warmHitCount_{0};
    uint16_t requestedSamples_ = 256;
    static constexpr std::size_t kUnderrunLogSize = 64;
    struct AtomicUnderrunRecord {
        std::atomic<uint64_t> sequence{0};
        std::atomic<uint64_t> position{0};
        std::atomic<uint32_t> silentFrames{0};
    };
    std::array<AtomicUnderrunRecord, kUnderrunLogSize> underrunLog_{};
};

} // namespace brickdjp
