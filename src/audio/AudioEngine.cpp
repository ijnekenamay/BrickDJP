#include "audio/AudioEngine.h"

#include "audio/AudioFade.h"
#include "audio/RateResampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace brickdjp {
namespace {

constexpr int kAudioRate = 48000;
constexpr int kChannels = 2;
constexpr int kBytesPerFrame = kChannels * static_cast<int>(sizeof(int16_t));
constexpr uint64_t kFadeFrames = 2400;

} // namespace

bool AudioEngine::open(std::string& error) {
    audioThreadPriorityAttempted_.store(false, std::memory_order_relaxed);
    audioThreadPriorityResultReady_.store(false, std::memory_order_relaxed);
    audioThreadPriorityEnabled_.store(false, std::memory_order_relaxed);
    SDL_AudioSpec desired{};
    desired.freq = kAudioRate;
    // Prefer 24-bit-in-32 output when the DAC supports it natively;
    // SDL reports the real format when format change is allowed.
    desired.format = AUDIO_S32SYS;
    desired.channels = kChannels;
    requestedSamples_ = 256;
    desired.samples = requestedSamples_;
    desired.callback = &AudioEngine::audioCallback;
    desired.userdata = this;
    SDL_AudioSpec obtained{};
    device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained,
                                  SDL_AUDIO_ALLOW_FORMAT_CHANGE);
    if (device_ && obtained.format != AUDIO_S32SYS) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
    output32_ = device_ != 0;
    if (!device_) {
        desired.format = AUDIO_S16SYS;
        device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, 0);
    }
    if (!device_) {
        error = std::string("AUDIO INIT FAILED: ") + SDL_GetError();
        return false;
    }
    SDL_Log("AUDIO: freq=%d channels=%d samples=%u format=%s (%.1f ms buffer)",
            obtained.freq, obtained.channels, obtained.samples,
            output32_ ? "S32(24bit)" : "S16",
            1000.0 * obtained.samples / std::max(1, obtained.freq));
    SDL_PauseAudioDevice(device_, 0);
    return true;
}

void AudioEngine::close() {
    if (!device_) return;
    SDL_PauseAudioDevice(device_, 1);
    SDL_CloseAudioDevice(device_);
    device_ = 0;
}

uint64_t AudioEngine::beginTrackLoad() noexcept {
    if (device_) {
        SDL_LockAudioDevice(device_);
        commands_.discardPending();
    }
    const uint64_t nextGeneration = generation_.load(std::memory_order_relaxed) + 1;
    const uint64_t nextTrackGeneration =
        trackGeneration_.load(std::memory_order_relaxed) + 1;
    if (activeWarmSlot_ < kWarmCacheSlotCount) {
        warmCache_.release(activeWarmSlot_);
        activeWarmSlot_ = kWarmCacheSlotCount;
    }
    warmCache_.invalidateAll();
    requestedFrame_.store(0, std::memory_order_relaxed);
    seekPlaying_.store(false, std::memory_order_relaxed);
    framesSnapshot_.store(0, std::memory_order_relaxed);
    sourceRateSnapshot_.store(0, std::memory_order_relaxed);
    positionSnapshot_.store(0, std::memory_order_relaxed);
    loopIn_.store(0, std::memory_order_relaxed);
    loopOut_.store(0, std::memory_order_relaxed);
    loopActiveRequested_.store(false, std::memory_order_relaxed);
    playingRequested_.store(false, std::memory_order_relaxed);
    eofGeneration_.store(UINT64_MAX, std::memory_order_relaxed);
    eofFrame_.store(UINT64_MAX, std::memory_order_relaxed);
    warmPlaybackGeneration_.store(0, std::memory_order_relaxed);
    warmPlaybackEnd_.store(0, std::memory_order_relaxed);
    rate_ = 1.0f;
    tempoRate_ = 1.0f;
    tempoRateSnapshot_.store(1.0f, std::memory_order_relaxed);
    trackGeneration_.store(nextTrackGeneration, std::memory_order_release);
    generation_.store(nextGeneration, std::memory_order_release);
    if (device_) SDL_UnlockAudioDevice(device_);
    return nextGeneration;
}

void AudioEngine::publishTrackInfo(uint64_t generation, uint64_t frames,
                                   int sourceRate) noexcept {
    if (generation_.load(std::memory_order_acquire) != generation) return;
    framesSnapshot_.store(frames, std::memory_order_relaxed);
    sourceRateSnapshot_.store(sourceRate, std::memory_order_relaxed);
}

bool AudioEngine::pushDecodedBlock(uint64_t generation, uint64_t startFrame,
                                   const int16_t* samples, std::size_t frames,
                                   double sourceStep) noexcept {
    if (generation_.load(std::memory_order_acquire) != generation) return false;
    return ring_.tryPush(generation, startFrame, samples, frames, sourceStep);
}

uint64_t AudioEngine::truncateRing(uint64_t keepBlocks) noexcept {
    return ring_.truncate(keepBlocks);
}

uint64_t AudioEngine::ringAvailableBlocks() const noexcept {
    return ring_.availableBlocks();
}

void AudioEngine::markEndOfStream(uint64_t generation,
                                  uint64_t terminalFrame) noexcept {
    eofFrame_.store(terminalFrame, std::memory_order_relaxed);
    eofGeneration_.store(generation, std::memory_order_release);
}

bool AudioEngine::streamEnded(uint64_t generation) const noexcept {
    return eofGeneration_.load(std::memory_order_acquire) == generation;
}

uint64_t AudioEngine::generation() const noexcept {
    return generation_.load(std::memory_order_acquire);
}

uint64_t AudioEngine::trackGeneration() const noexcept {
    return trackGeneration_.load(std::memory_order_acquire);
}

bool AudioEngine::publishWarmRegion(std::size_t index, uint64_t trackGeneration,
                                    uint64_t cacheKey, uint64_t startFrame,
                                    const int16_t* samples, std::size_t frames,
                                    double sourceStep) noexcept {
    if (trackGeneration_.load(std::memory_order_acquire) != trackGeneration) return false;
    if (!warmCache_.publish(index, trackGeneration, cacheKey, startFrame,
                            samples, frames, sourceStep)) {
        return false;
    }
    if (trackGeneration_.load(std::memory_order_acquire) != trackGeneration) {
        warmCache_.clear(index);
        return false;
    }
    return true;
}

bool AudioEngine::warmCacheContains(uint64_t frame) const noexcept {
    return warmCache_.contains(trackGeneration_.load(std::memory_order_acquire),
                               warmCacheKey(), frame);
}

bool AudioEngine::warmRegionWritable(std::size_t index) const noexcept {
    return warmCache_.writable(index);
}

void AudioEngine::clearWarmRegion(std::size_t index) noexcept {
    warmCache_.clear(index);
}

uint64_t AudioEngine::warmPlaybackGeneration() const noexcept {
    return warmPlaybackGeneration_.load(std::memory_order_acquire);
}

uint64_t AudioEngine::warmPlaybackEnd() const noexcept {
    return warmPlaybackEnd_.load(std::memory_order_acquire);
}

uint64_t AudioEngine::warmHitCount() const noexcept {
    return warmHitCount_.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::warmCacheKey() const noexcept {
    if (!masterTempoSnapshot_.load(std::memory_order_acquire)) return 0;
    // Quantize to 0.1% tempo buckets so small tempo tweaks do not
    // invalidate every warm region; the source-step error is inaudible
    // over a warm window and the ring takes over seamlessly.
    const double scaledRate = static_cast<double>(
        tempoRateSnapshot_.load(std::memory_order_acquire)) * 1000.0;
    const auto pitch = static_cast<uint64_t>(
        std::llround(pitchSemitones()) + 12) << 16;
    return UINT64_C(0x8000000000000000) | pitch |
           (multiResStretch() ? UINT64_C(1) << 24 : 0) |
           static_cast<uint64_t>(std::llround(scaledRate));
}

uint64_t AudioEngine::requestedFrame() const noexcept {
    return requestedFrame_.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::loopIn() const noexcept {
    return loopIn_.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::loopOut() const noexcept {
    return loopOut_.load(std::memory_order_relaxed);
}

bool AudioEngine::loopEnabled() const noexcept {
    return loopActiveRequested_.load(std::memory_order_relaxed);
}

bool AudioEngine::play() {
    if (!framesSnapshot_.load(std::memory_order_relaxed)) return false;
    return post({AudioCommandType::SetPlaying, 0, 0, 0, 1.0f, true});
}

bool AudioEngine::pause() {
    return post({AudioCommandType::SetPlaying, 0, 0, 0, 1.0f, false});
}

bool AudioEngine::seek(uint64_t frame, bool playAfterSeek) {
    const uint64_t frameCount = framesSnapshot_.load(std::memory_order_relaxed);
    if (!frameCount) return false;
    return post({AudioCommandType::Seek, std::min(frame, frameCount - 1), 0, 0, 1.0f,
                 playAfterSeek, 1.0f, SDL_GetTicks()});
}

bool AudioEngine::setRate(float rate, bool masterTempo, float stretchRate) {
    return post({AudioCommandType::SetRate, 0, 0, 0, rate, masterTempo, stretchRate});
}

bool AudioEngine::masterTempoEnabled() const noexcept {
    return masterTempoSnapshot_.load(std::memory_order_acquire);
}

float AudioEngine::tempoRate() const noexcept {
    return tempoRateSnapshot_.load(std::memory_order_acquire);
}

void AudioEngine::setPitchSemitones(double semitones) noexcept {
    pitchSemitonesSnapshot_.store(
        std::clamp(semitones, -12.0, 12.0), std::memory_order_release);
}

double AudioEngine::pitchSemitones() const noexcept {
    return pitchSemitonesSnapshot_.load(std::memory_order_acquire);
}

void AudioEngine::setMultiResStretch(bool enabled) noexcept {
    multiResStretchSnapshot_.store(enabled, std::memory_order_release);
}

bool AudioEngine::multiResStretch() const noexcept {
    return multiResStretchSnapshot_.load(std::memory_order_acquire);
}

bool AudioEngine::setLoop(uint64_t loopIn, uint64_t loopOut, bool active) {
    const uint64_t oldIn = loopIn_.load(std::memory_order_relaxed);
    const uint64_t oldOut = loopOut_.load(std::memory_order_relaxed);
    const bool oldActive = loopActiveRequested_.load(std::memory_order_relaxed);
    loopIn_.store(loopIn, std::memory_order_relaxed);
    loopOut_.store(loopOut, std::memory_order_relaxed);
    loopActiveRequested_.store(active, std::memory_order_relaxed);

    const bool requiresRestart = active || oldActive != active;
    if (!requiresRestart || seek(position(), playing())) return true;

    loopIn_.store(oldIn, std::memory_order_relaxed);
    loopOut_.store(oldOut, std::memory_order_relaxed);
    loopActiveRequested_.store(oldActive, std::memory_order_relaxed);
    return false;
}

uint64_t AudioEngine::position() const noexcept {
    return positionSnapshot_.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::frames() const noexcept {
    return framesSnapshot_.load(std::memory_order_relaxed);
}

bool AudioEngine::playing() const noexcept {
    return playingRequested_.load(std::memory_order_relaxed);
}

bool AudioEngine::loopActive() const noexcept {
    return loopActiveRequested_.load(std::memory_order_relaxed);
}

uint64_t AudioEngine::underrunCount() const noexcept {
    return underrunCount_.load(std::memory_order_relaxed);
}

std::size_t AudioEngine::readUnderrunLog(UnderrunRecord* records, std::size_t capacity,
                                         uint64_t& nextSequence) const noexcept {
    if (!records || capacity == 0) return 0;
    const uint64_t latest = underrunCount_.load(std::memory_order_acquire);
    const uint64_t earliest = latest > kUnderrunLogSize ? latest - kUnderrunLogSize + 1 : 1;
    uint64_t sequence = std::max(nextSequence + 1, earliest);
    std::size_t count = 0;
    while (sequence <= latest && count < capacity) {
        const auto& entry = underrunLog_[(sequence - 1) % kUnderrunLogSize];
        const uint64_t expected = sequence * 2;
        if (entry.sequence.load(std::memory_order_acquire) == expected) {
            const uint64_t position = entry.position.load(std::memory_order_relaxed);
            const uint32_t silentFrames = entry.silentFrames.load(std::memory_order_relaxed);
            if (entry.sequence.load(std::memory_order_acquire) == expected) {
                records[count++] = {sequence, position, silentFrames};
                nextSequence = sequence;
            }
        }
        ++sequence;
    }
    return count;
}

bool AudioEngine::adaptBufferAfterUnderrun(std::string& error) {
    if (underrunCount_.load(std::memory_order_acquire) == 0) return true;
    bool expected = false;
    if (!bufferIncreaseAttempted_.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
        return true;
    }
    if (!device_ || requestedSamples_ >= 512) return true;

    SDL_AudioSpec desired{};
    desired.freq = kAudioRate;
    desired.format = output32_ ? AUDIO_S32SYS : AUDIO_S16SYS;
    desired.channels = kChannels;
    desired.samples = 512;
    desired.callback = &AudioEngine::audioCallback;
    desired.userdata = this;
    const SDL_AudioDeviceID previous = device_;
    SDL_PauseAudioDevice(previous, 1);
    const SDL_AudioDeviceID replacement =
        SDL_OpenAudioDevice(nullptr, 0, &desired, nullptr, 0);
    if (!replacement) {
        error = std::string("AUDIO BUFFER INCREASE FAILED: ") + SDL_GetError();
        SDL_PauseAudioDevice(previous, 0);
        return false;
    }

    device_ = replacement;
    requestedSamples_ = 512;
    audioThreadPriorityAttempted_.store(false, std::memory_order_relaxed);
    audioThreadPriorityResultReady_.store(false, std::memory_order_relaxed);
    audioThreadPriorityEnabled_.store(false, std::memory_order_relaxed);
    SDL_CloseAudioDevice(previous);
    SDL_PauseAudioDevice(device_, 0);
    return true;
}

bool AudioEngine::audioThreadPriorityAttempted() const noexcept {
    return audioThreadPriorityResultReady_.load(std::memory_order_acquire);
}

bool AudioEngine::audioThreadPriorityEnabled() const noexcept {
    return audioThreadPriorityEnabled_.load(std::memory_order_acquire);
}

void AudioEngine::setEqSettings(const EqSettings& settings) noexcept {
    eqSequence_.fetch_add(1, std::memory_order_acq_rel);  // odd: writing
    pendingEq_ = settings;
    eqSequence_.fetch_add(1, std::memory_order_release);  // even: ready
}

void AudioEngine::setDacKeepAlive(int level) noexcept {
    dacKeepAlive_.store(std::clamp(level, 0, 2), std::memory_order_relaxed);
}

int AudioEngine::dacKeepAlive() const noexcept {
    return dacKeepAlive_.load(std::memory_order_relaxed);
}

void AudioEngine::setTestSignalSettings(
    const TestSignalSettings& settings) noexcept {
    testSequence_.fetch_add(1, std::memory_order_acq_rel);
    pendingTest_ = settings;
    testSequence_.fetch_add(1, std::memory_order_release);
}

bool AudioEngine::testSignalActive() const noexcept {
    return testActiveSnapshot_.load(std::memory_order_relaxed);
}
float AudioEngine::testSignalRemainingSeconds() const noexcept {
    return testRemainingSnapshot_.load(std::memory_order_relaxed);
}
float AudioEngine::testSignalFrequency() const noexcept {
    return testFrequencySnapshot_.load(std::memory_order_relaxed);
}
float AudioEngine::outputPeak() const noexcept {
    return outputPeakSnapshot_.load(std::memory_order_relaxed);
}
float AudioEngine::limiterReductionDb() const noexcept {
    return limiterReductionSnapshot_.load(std::memory_order_relaxed);
}

void AudioEngine::applyPendingOutputSettings() noexcept {
    uint64_t sequence = eqSequence_.load(std::memory_order_acquire);
    if (sequence != appliedEqSequence_ && (sequence & 1U) == 0) {
        EqSettings settings = pendingEq_;
        if (eqSequence_.load(std::memory_order_acquire) == sequence) {
            eq_.setSettings(settings);
            appliedEqSequence_ = sequence;
        }
    }
    sequence = testSequence_.load(std::memory_order_acquire);
    if (sequence != appliedTestSequence_ && (sequence & 1U) == 0) {
        TestSignalSettings settings = pendingTest_;
        if (testSequence_.load(std::memory_order_acquire) == sequence) {
            testSignal_.setSettings(settings);
            appliedTestSequence_ = sequence;
        }
    }
}

void AudioEngine::finishOutput() noexcept {
    outputPeakSnapshot_.store(eq_.peak(), std::memory_order_relaxed);
    limiterReductionSnapshot_.store(eq_.limiterReductionDb(),
                                    std::memory_order_relaxed);
    testActiveSnapshot_.store(testSignal_.active(), std::memory_order_relaxed);
    testRemainingSnapshot_.store(testSignal_.remainingSeconds(),
                                 std::memory_order_relaxed);
    testFrequencySnapshot_.store(testSignal_.currentFrequency(),
                                 std::memory_order_relaxed);
}

void AudioEngine::processOutput32(const int16_t* input, int32_t* output,
                                  std::size_t frames) noexcept {
    eq_.processTo32(input, output, frames);
    const int keepAliveLevel = dacKeepAlive_.load(std::memory_order_relaxed);
    if (keepAliveLevel > 0) {
        for (std::size_t i = 0; i < frames * kChannels; ++i) {
            uint32_t state = keepAliveNoiseState_;
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            keepAliveNoiseState_ = state;
            const int noise16 = keepAliveLevel == 1
                ? static_cast<int>((state >> 16) & 0x03U) - 2
                : static_cast<int>((state >> 16) & 0x0fU) - 8;
            const int64_t mixed = static_cast<int64_t>(output[i]) +
                                  static_cast<int64_t>(noise16) * 65536;
            output[i] = static_cast<int32_t>(std::clamp<int64_t>(
                mixed, -2147483648LL, 2147483647LL));
        }
    }
    finishOutput();
}

void AudioEngine::processOutput(int16_t* output, std::size_t frames) noexcept {
    eq_.process(output, frames);
    if (clickEnabled_.load(std::memory_order_relaxed)) {
        const double bpm = clickBpm_.load(std::memory_order_relaxed);
        if (bpm > 0.0) {
            const double beat = 48000.0 * 60.0 / bpm;
            const double pos = static_cast<double>(
                positionSnapshot_.load(std::memory_order_relaxed));
            const int64_t beatIndex = static_cast<int64_t>(
                (pos - clickPhase_.load(std::memory_order_relaxed)) / beat);
            if (beatIndex != lastClickBeat_) {
                lastClickBeat_ = beatIndex;
                clickRemaining_ = 1440;  // 30 ms
            }
        }
    }
    if (clickRemaining_ > 0) {
        for (std::size_t i = 0; i < frames && clickRemaining_ > 0; ++i) {
            const float env = clickRemaining_ / 1440.0f;
            const int16_t click = static_cast<int16_t>(
                ((clickRemaining_ % 48) < 24 ? 1 : -1) * 6000 * env);
            for (std::size_t ch = 0; ch < kChannels; ++ch) {
                const int mixed = output[i * kChannels + ch] + click;
                output[i * kChannels + ch] = static_cast<int16_t>(
                    std::clamp(mixed, -32768, 32767));
            }
            --clickRemaining_;
        }
    }
    const int keepAliveLevel = dacKeepAlive_.load(std::memory_order_relaxed);
    if (keepAliveLevel > 0) {
        // Some USB DACs auto-mute on digital silence and take 0.5-1 s to
        // wake, cutting the head of every track. A constant noise floor
        // keeps such DACs awake: LOW is about -89 dBFS RMS for exact-zero
        // detectors and club PA gain, HIGH about -76 dBFS RMS for DACs
        // with a higher silence threshold. Added after the limiter so EQ
        // boosts cannot raise it.
        for (std::size_t i = 0; i < frames * kChannels; ++i) {
            uint32_t state = keepAliveNoiseState_;
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            keepAliveNoiseState_ = state;
            const int noise = keepAliveLevel == 1
                ? static_cast<int>((state >> 16) & 0x03U) - 2
                : static_cast<int>((state >> 16) & 0x0fU) - 8;
            const int mixed = static_cast<int>(output[i]) + noise;
            output[i] = static_cast<int16_t>(
                std::clamp(mixed, -32768, 32767));
        }
    }
    finishOutput();
}

bool AudioEngine::post(const AudioCommand& command) noexcept {
    return commands_.tryPush(command);
}

void AudioEngine::audioCallback(void* userdata, Uint8* output, int length) noexcept {
    auto* engine = static_cast<AudioEngine*>(userdata);
    bool expected = false;
    if (engine->audioThreadPriorityAttempted_.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
#if defined(__linux__)
        sched_param parameters{};
        const int maximumPriority = sched_get_priority_max(SCHED_FIFO);
        const int minimumPriority = sched_get_priority_min(SCHED_FIFO);
        const bool canSetPriority = maximumPriority >= minimumPriority &&
                                    minimumPriority >= 1;
        if (canSetPriority) {
            parameters.sched_priority = std::max(
                minimumPriority, maximumPriority > minimumPriority
                    ? maximumPriority - 1
                    : minimumPriority);
        }
        const bool enabled = canSetPriority &&
            pthread_setschedparam(pthread_self(), SCHED_FIFO, &parameters) == 0;
        engine->audioThreadPriorityEnabled_.store(enabled, std::memory_order_release);
#else
        engine->audioThreadPriorityEnabled_.store(false, std::memory_order_release);
#endif
        engine->audioThreadPriorityResultReady_.store(true, std::memory_order_release);
    }
    engine->render(output, length);
}

const AudioBlock* AudioEngine::currentBlock() noexcept {
    const AudioBlock* block = ring_.front();
    while (block && block->generation != renderGeneration_) {
        ring_.pop();
        blockOffset_ = 0;
        block = ring_.front();
    }
    return block;
}

std::size_t AudioEngine::advanceSourceFrames(std::size_t frames) noexcept {
    while (frames > 0) {
        const AudioBlock* block = currentBlock();
        if (!block) return frames;
        if (blockOffset_ >= block->frames) {
            blockOffset_ -= block->frames;
            ring_.pop();
            continue;
        }
        const std::size_t available = block->frames - blockOffset_;
        const std::size_t advance = std::min(frames, available);
        for (std::size_t i = 0; i < advance; ++i) {
            if (rateHistoryCount_ == 64) {
                std::memmove(rateHistory_.data(), rateHistory_.data() + 2,
                             63 * 2 * sizeof(int16_t));
                rateHistoryCount_ = 63;
            }
            rateHistory_[rateHistoryCount_ * 2] =
                block->samples[(blockOffset_ + i) * 2];
            rateHistory_[rateHistoryCount_ * 2 + 1] =
                block->samples[(blockOffset_ + i) * 2 + 1];
            ++rateHistoryCount_;
        }
        blockOffset_ += advance;
        frames -= advance;
        if (blockOffset_ == block->frames) {
            blockOffset_ = 0;
            ring_.pop();
        }
    }
    return 0;
}

void AudioEngine::recordUnderrun(uint32_t silentFrames) noexcept {
    const uint64_t sequence = underrunCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    auto& entry = underrunLog_[(sequence - 1) % kUnderrunLogSize];
    entry.sequence.store(sequence * 2 - 1, std::memory_order_release);
    entry.position.store(positionSnapshot_.load(std::memory_order_relaxed),
                         std::memory_order_relaxed);
    entry.silentFrames.store(silentFrames, std::memory_order_relaxed);
    entry.sequence.store(sequence * 2, std::memory_order_release);
}

void AudioEngine::smoothTransition(int16_t* output, std::size_t frames) noexcept {
    for (std::size_t frame = 0; frame < frames; ++frame) {
        if (fadeInFrames_ == 0) {
            lastOutput_[0] = output[(frames - 1) * kChannels];
            lastOutput_[1] = output[(frames - 1) * kChannels + 1];
            return;
        }
        const float gain = seekFadeInGain(fadeInFrames_);
        for (std::size_t channel = 0; channel < kChannels; ++channel) {
            const std::size_t index = frame * kChannels + channel;
            const float sample = output[index] * gain + transitionFrom_[channel] * (1.0f - gain);
            output[index] = static_cast<int16_t>(std::clamp(sample, -32768.0f, 32767.0f));
            lastOutput_[channel] = output[index];
        }
        if (fadeInFrames_ > 0) --fadeInFrames_;
    }
}

void AudioEngine::render(Uint8* output, int length) noexcept {
    std::memset(output, 0, static_cast<std::size_t>(length));
    applyPendingOutputSettings();

    const auto synchronizeGeneration = [this] {
        const uint64_t requestedGeneration = generation_.load(std::memory_order_acquire);
        if (requestedGeneration == renderGeneration_) return;
        if (activeWarmSlot_ < kWarmCacheSlotCount) {
            warmCache_.release(activeWarmSlot_);
            activeWarmSlot_ = kWarmCacheSlotCount;
        }
        renderGeneration_ = requestedGeneration;
        transitionFrom_ = lastOutput_;
        fadeInFrames_ = kMicroFadeFrames;
        const AudioBlock* queuedBlock = ring_.front();
        while (queuedBlock && queuedBlock->generation != requestedGeneration) {
            ring_.pop();
            queuedBlock = ring_.front();
        }
        blockOffset_ = 0;
        pendingAdvance_ = 0;
        phase_ = 0.0;
        rateHistoryCount_ = 0;
        warmOffset_ = 0.0;
        warmPlaybackGeneration_.store(0, std::memory_order_relaxed);
        warmPlaybackEnd_.store(0, std::memory_order_relaxed);
        playing_ = seekPlaying_.load(std::memory_order_relaxed);
        const uint64_t requestedFrame = requestedFrame_.load(std::memory_order_relaxed);
        positionSnapshot_.store(requestedFrame, std::memory_order_relaxed);
        WarmWindow window;
        bool claimed = warmCache_.claim(trackGeneration_.load(std::memory_order_acquire),
                                        warmCacheKey(), requestedFrame, activeWarmSlot_, window);
        const uint64_t loopIn = loopIn_.load(std::memory_order_relaxed);
        const uint64_t loopOut = loopOut_.load(std::memory_order_relaxed);
        const bool looping = loopActiveRequested_.load(std::memory_order_relaxed) &&
                             loopOut > loopIn;
        if (claimed && looping &&
            (requestedFrame < loopIn || requestedFrame >= loopOut)) {
            warmCache_.release(activeWarmSlot_);
            activeWarmSlot_ = kWarmCacheSlotCount;
            claimed = false;
        }
        if (claimed) {
            activeWarmWindow_ = window;
            if (looping) {
                const double framesUntilLoopOut =
                    static_cast<double>(loopOut) -
                    static_cast<double>(window.startFrame);
                activeWarmWindow_.frames = std::min(
                    activeWarmWindow_.frames,
                    static_cast<std::size_t>(framesUntilLoopOut / window.sourceStep));
            }
            if (activeWarmWindow_.frames == 0) {
                warmCache_.release(activeWarmSlot_);
                activeWarmSlot_ = kWarmCacheSlotCount;
                claimed = false;
            }
        }
        if (claimed) {
            warmOffset_ = (static_cast<double>(requestedFrame) -
                           static_cast<double>(activeWarmWindow_.startFrame)) /
                          activeWarmWindow_.sourceStep;
            warmPlaybackEnd_.store(static_cast<uint64_t>(
                static_cast<double>(activeWarmWindow_.startFrame) +
                static_cast<double>(activeWarmWindow_.frames) *
                    activeWarmWindow_.sourceStep),
                std::memory_order_relaxed);
            warmPlaybackGeneration_.store(requestedGeneration, std::memory_order_release);
            warmHitCount_.fetch_add(1, std::memory_order_relaxed);
        }
    };

    synchronizeGeneration();
    AudioCommand command;
    while (commands_.tryPop(command)) {
        switch (command.type) {
            case AudioCommandType::SetPlaying:
                playing_ = command.flag;
                break;
            case AudioCommandType::Seek: {
                requestedFrame_.store(command.position, std::memory_order_relaxed);
                seekPlaying_.store(command.flag, std::memory_order_relaxed);
                const uint64_t nextGeneration =
                    generation_.load(std::memory_order_relaxed) + 1;
                generation_.store(nextGeneration, std::memory_order_release);
                synchronizeGeneration();
                SDL_Log("SEEK_LATENCY dispatch_to_apply_ms=%u warm=%d",
                        SDL_GetTicks() - command.queuedAtMs,
                        activeWarmSlot_ < kWarmCacheSlotCount ? 1 : 0);
                break;
            }
            case AudioCommandType::SetRate:
            {
                const float newRate = std::clamp(command.rate, 0.01f, 2.0f);
                const float newStretchRate =
                    std::clamp(command.stretchRate, 0.01f, 2.0f);
                const bool newMasterTempo = command.flag;
                // Phase 2: tempo changes within Master Tempo are
                // continuous (decode thread retunes the stretcher
                // per block); only toggling MT restarts the stream.
                const bool restart = masterTempo_ != newMasterTempo;
                const bool canRestart = framesSnapshot_.load(std::memory_order_relaxed) > 0;
                tempoRate_ = newStretchRate;
                masterTempo_ = newMasterTempo;
                tempoRateSnapshot_.store(newStretchRate, std::memory_order_release);
                masterTempoSnapshot_.store(newMasterTempo, std::memory_order_release);
                if (restart && canRestart) {
                    rate_ = newRate;
                    requestedFrame_.store(positionSnapshot_.load(std::memory_order_relaxed),
                                          std::memory_order_relaxed);
                    seekPlaying_.store(playing_, std::memory_order_relaxed);
                    const uint64_t nextGeneration =
                        generation_.load(std::memory_order_relaxed) + 1;
                    generation_.store(nextGeneration, std::memory_order_release);
                    synchronizeGeneration();
                } else {
                    rate_ = newRate;
                }
                break;
            }
            case AudioCommandType::SetLoop:
                loopIn_.store(command.loopIn, std::memory_order_relaxed);
                loopOut_.store(command.loopOut, std::memory_order_relaxed);
                loopActiveRequested_.store(command.flag, std::memory_order_relaxed);
                break;
        }
    }

    if (!playing_) {
        const std::size_t frames = static_cast<std::size_t>(
            length / (output32_ ? kChannels * 4 : kBytesPerFrame));
        int16_t* out = output32_ ? scratch16_.data()
                                 : reinterpret_cast<int16_t*>(output);
        testSignal_.render(out, frames);
        smoothTransition(out, frames);
        if (output32_)
            processOutput32(out, reinterpret_cast<int32_t*>(output), frames);
        else
            processOutput(out, frames);
        playingRequested_.store(false, std::memory_order_relaxed);
        return;
    }

    const std::size_t outputFrames = static_cast<std::size_t>(
        length / (output32_ ? kChannels * 4 : kBytesPerFrame));
    int16_t* out = output32_ ? scratch16_.data()
                             : reinterpret_cast<int16_t*>(output);
    if (output32_) std::memset(out, 0, outputFrames * kBytesPerFrame);
    std::size_t produced = 0;
    const uint64_t totalFrames = framesSnapshot_.load(std::memory_order_relaxed);
    const bool loopEnabled = loopActiveRequested_.load(std::memory_order_relaxed);
    const uint64_t loopInValue = loopIn_.load(std::memory_order_relaxed);
    const uint64_t loopOutValue = loopOut_.load(std::memory_order_relaxed);
    const uint64_t markedEnd = streamEnded(renderGeneration_)
        ? eofFrame_.load(std::memory_order_acquire)
        : UINT64_MAX;
    const uint64_t terminalFrame = markedEnd != UINT64_MAX
        ? markedEnd
        : (loopEnabled ? UINT64_MAX : totalFrames);
    const auto fadeGain = [terminalFrame](double sourcePosition) {
        if (terminalFrame == UINT64_MAX ||
            sourcePosition < static_cast<double>(terminalFrame) - kFadeFrames) {
            return 1.0f;
        }
        return static_cast<float>(std::clamp(
            (static_cast<double>(terminalFrame) - sourcePosition) /
                static_cast<double>(kFadeFrames),
            0.0, 1.0));
    };

    for (; produced < outputFrames; ++produced) {
        if (activeWarmSlot_ < kWarmCacheSlotCount) {
            if (warmOffset_ >= static_cast<double>(activeWarmWindow_.frames)) {
                const double overshoot = warmOffset_ -
                    static_cast<double>(activeWarmWindow_.frames);
                pendingAdvance_ = static_cast<std::size_t>(overshoot);
                phase_ = overshoot - static_cast<double>(pendingAdvance_);
                warmCache_.release(activeWarmSlot_);
                activeWarmSlot_ = kWarmCacheSlotCount;
                continue;
            }
            const std::size_t offset = static_cast<std::size_t>(warmOffset_);
            const float fraction = static_cast<float>(warmOffset_ -
                                                       static_cast<double>(offset));
            if (rate_ == 1.0f && fraction == 0.0f) {
                out[produced * kChannels] =
                    activeWarmWindow_.samples[offset * kChannels];
                out[produced * kChannels + 1] =
                    activeWarmWindow_.samples[offset * kChannels + 1];
            } else {
                std::array<float, RateResampler::kTaps> coeff{};
                RateResampler::coefficients(fraction, rate_, coeff);
                float value[2] = {0.0f, 0.0f};
                for (int tap = 0; tap < RateResampler::kTaps; ++tap) {
                    const int index = static_cast<int>(offset) +
                                      RateResampler::kFirstTap + tap;
                    const std::size_t clamped = static_cast<std::size_t>(
                        std::clamp(index, 0,
                                   static_cast<int>(activeWarmWindow_.frames) - 1));
                    const float c = coeff[static_cast<std::size_t>(tap)];
                    value[0] += c * static_cast<float>(
                        activeWarmWindow_.samples[clamped * kChannels]);
                    value[1] += c * static_cast<float>(
                        activeWarmWindow_.samples[clamped * kChannels + 1]);
                }
                for (int channel = 0; channel < kChannels; ++channel) {
                    out[produced * kChannels + static_cast<std::size_t>(channel)] =
                        static_cast<int16_t>(std::clamp(
                            value[channel], -32768.0f, 32767.0f));
                }
            }
            const double sourcePosition =
                static_cast<double>(activeWarmWindow_.startFrame) +
                warmOffset_ * activeWarmWindow_.sourceStep;
            if (!loopEnabled && terminalFrame != UINT64_MAX &&
                sourcePosition >= static_cast<double>(terminalFrame)) {
                playing_ = false;
                positionSnapshot_.store(terminalFrame, std::memory_order_relaxed);
                break;
            }
            const float gain = fadeGain(sourcePosition) *
                loopBoundaryGain(sourcePosition, loopInValue, loopOutValue, loopEnabled);
            for (int channel = 0; channel < kChannels; ++channel) {
                const std::size_t sampleIndex =
                    produced * kChannels + static_cast<std::size_t>(channel);
                out[sampleIndex] = static_cast<int16_t>(
                    static_cast<float>(out[sampleIndex]) * gain);
            }
            positionSnapshot_.store(static_cast<uint64_t>(sourcePosition),
                                    std::memory_order_relaxed);
            warmOffset_ += rate_;
            continue;
        }

        if (pendingAdvance_ > 0) {
            pendingAdvance_ = advanceSourceFrames(pendingAdvance_);
            if (pendingAdvance_ > 0) break;
        }

        const AudioBlock* block = currentBlock();
        if (!block || blockOffset_ >= block->frames) break;
        const uint64_t position = static_cast<uint64_t>(
            static_cast<double>(block->startFrame) +
            (static_cast<double>(blockOffset_) + phase_) * block->sourceStep);
        if (!loopEnabled && terminalFrame != UINT64_MAX &&
            position >= terminalFrame) {
            playing_ = false;
            positionSnapshot_.store(terminalFrame, std::memory_order_relaxed);
            break;
        }

        const float fraction = static_cast<float>(phase_);
        const float gain = fadeGain(static_cast<double>(position)) *
            loopBoundaryGain(static_cast<double>(position), loopInValue,
                             loopOutValue, loopEnabled);
        if (rate_ == 1.0f && fraction == 0.0f) {
            for (int channel = 0; channel < kChannels; ++channel) {
                const std::size_t channelIndex = static_cast<std::size_t>(channel);
                out[produced * kChannels + channelIndex] =
                    static_cast<int16_t>(std::clamp(
                        static_cast<float>(
                            block->samples[blockOffset_ * kChannels + channelIndex]) *
                            gain,
                        -32768.0f, 32767.0f));
            }
        } else {
            std::array<float, RateResampler::kTaps> coeff{};
            RateResampler::coefficients(fraction, rate_, coeff);
            float value[2] = {0.0f, 0.0f};
            for (int tap = 0; tap < RateResampler::kTaps; ++tap) {
                const int index = static_cast<int>(blockOffset_) +
                                  RateResampler::kFirstTap + tap;
                const int16_t* samples = nullptr;
                if (index >= 0) {
                    samples = ring_.peekFrame(static_cast<std::size_t>(index));
                } else if (rateHistoryCount_ +
                               static_cast<std::size_t>(index) <
                           rateHistoryCount_) {
                    samples = &rateHistory_[(rateHistoryCount_ +
                                             static_cast<std::size_t>(index)) * 2];
                }
                if (!samples) {
                    samples = &block->samples[blockOffset_ * kChannels];
                }
                const float c = coeff[static_cast<std::size_t>(tap)];
                value[0] += c * static_cast<float>(samples[0]);
                value[1] += c * static_cast<float>(samples[1]);
            }
            for (int channel = 0; channel < kChannels; ++channel) {
                out[produced * kChannels + static_cast<std::size_t>(channel)] =
                    static_cast<int16_t>(std::clamp(
                        value[channel] * gain, -32768.0f, 32767.0f));
            }
        }
        positionSnapshot_.store(position, std::memory_order_relaxed);

        phase_ += rate_;
        const auto advance = static_cast<std::size_t>(phase_);
        phase_ -= static_cast<double>(advance);
        pendingAdvance_ += advance;
        pendingAdvance_ = advanceSourceFrames(pendingAdvance_);
    }

    if (awaitingAudio_ && produced > 0) {
        transitionFrom_ = lastOutput_;
        fadeInFrames_ = kMicroFadeFrames;
    }
    awaitingAudio_ = produced < outputFrames && !streamEnded(renderGeneration_);
    smoothTransition(out, outputFrames);
    if (output32_)
        processOutput32(out, reinterpret_cast<int32_t*>(output),
                        outputFrames);
    else
        processOutput(out, outputFrames);
    if (!playing_) {
        playingRequested_.store(false, std::memory_order_relaxed);
        return;
    }

    if (produced < outputFrames && !streamEnded(renderGeneration_)) {
        recordUnderrun(static_cast<uint32_t>(outputFrames - produced));
    } else if (produced < outputFrames && streamEnded(renderGeneration_)) {
        const uint64_t endFrame = eofFrame_.load(std::memory_order_relaxed);
        const uint64_t frameCount = endFrame == UINT64_MAX
            ? framesSnapshot_.load(std::memory_order_relaxed)
            : endFrame;
        playing_ = false;
        if (frameCount) positionSnapshot_.store(frameCount, std::memory_order_relaxed);
    }
    playingRequested_.store(playing_, std::memory_order_relaxed);
}

} // namespace brickdjp
