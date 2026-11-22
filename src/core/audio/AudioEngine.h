#pragma once

#include "core/audio/AudioFormat.h"
#include "core/audio/AudioOutput.h"
#include "core/audio/PcmRingBuffer.h"
#include "core/audio/PitchShifter.h"
#include "core/concurrency/SpscQueue.h"
#include "core/concurrency/TripleBuffer.h"
#include "core/domain/DeckCommand.h"
#include "core/domain/DeckController.h"

#include <cstddef>
#include <cstdint>
#include <atomic>
#include <memory>

namespace djplayer::audio {

// Real-time audio engine (TECHNICAL_ARCHITECTURE §4, §5).
// Executes inside the audio callback (deadline-driven, zero heap allocation,
// zero mutexes, zero I/O, zero exceptions, ARC-001).
// Consumes commands from an SPSC queue and renders audio from a prebuffered PCM ring.
class AudioEngine {
public:
    static constexpr std::size_t kDefaultRingCapacityFrames = 48'000 * 8;  // 8 seconds @ 48kHz
    static constexpr std::size_t kCommandQueueCapacity = 128;
    static constexpr std::size_t kFadeSamples = 96;  // ~2ms @ 48kHz (SPEC §7.2)
    // Minimum prebuffer for "ready to play" (2 seconds @ 48kHz)
    static constexpr std::size_t kMinPrebufferFrames = 48'000 * 2;

    explicit AudioEngine(std::size_t ring_capacity = kDefaultRingCapacityFrames);
    ~AudioEngine() = default;

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Called by UI / Input threads (lock-free)
    bool enqueueCommand(const domain::DeckCommand& cmd) noexcept;

    // Called by Decoder worker (lock-free)
    std::size_t writePcm(const float* interleaved, std::size_t frames) noexcept;
    [[nodiscard]] std::size_t ringBufferWritableFrames() const noexcept;
    void clearPcm() noexcept;

    // Called by UI thread (lock-free, wait-free)
    domain::DeckStateSnapshot readSnapshot() noexcept;

    // Seek hand-off between the audio thread and the decoder thread.
    // The audio thread publishes a target frame whenever the deck reports a
    // playhead discontinuity; the decoder thread re-aligns its stream and
    // acknowledges. Audio is muted until the acknowledgement arrives.
    struct SeekRequest {
        std::uint32_t generation{0};
        std::uint64_t frame{0};
    };

    // Called by the decoder thread.
    [[nodiscard]] bool pendingSeek(SeekRequest& out) const noexcept;
    void acknowledgeSeek(std::uint32_t generation) noexcept;

    // Check if enough audio data is buffered to start playback (SPEC A1)
    [[nodiscard]] bool isReadyToPlay() const noexcept;

    // Output level in dB (SPEC SYS-003: default -6 dB, range -12..0 dB)
    void setOutputGainDb(float db) noexcept;

    // Real-time render callback (Audio thread)
    void render(float* interleaved_out, std::size_t frames) noexcept;

    // Static trampoline matching AudioRenderCallback
    static void renderCallback(void* user,
                               float* interleaved_out,
                               std::size_t frames) noexcept;

    [[nodiscard]] domain::DeckController& deckController() noexcept { return deck_; }

private:
    domain::DeckController deck_{};
    PcmRingBuffer ring_buffer_;
    concurrency::SpscQueue<domain::DeckCommand, kCommandQueueCapacity> command_queue_{};
    concurrency::TripleBuffer<domain::DeckStateSnapshot> state_buffer_{};

    // Pitch shifting / time stretching (SPEC §7.6)
    PitchShifter pitch_shifter_;

    float output_gain_linear_{0.501187f};  // -6 dB
    float current_fade_gain_{0.0f};        // 0.0f (silence) to 1.0f (full)

    // Seek hand-off (audio thread -> decoder thread). Single writer each.
    std::atomic<std::uint32_t> seek_generation_{0};
    std::atomic<std::uint32_t> seek_ack_generation_{0};
    std::atomic<std::uint64_t> seek_target_frame_{0};
    std::uint32_t last_deck_seek_serial_{0};

    // Fractional resampling state for variable-speed playback
    double sub_frame_pos_{0.0};
    float last_sample_left_{0.0f};
    float last_sample_right_{0.0f};

    // Temporary buffers for pitch shifting
    std::vector<float> pitch_input_buffer_;
    std::vector<float> pitch_output_buffer_;

    void updatePitchShifter() noexcept;
    [[nodiscard]] bool needsPitchShifting() const noexcept;
};

}  // namespace djplayer::audio
