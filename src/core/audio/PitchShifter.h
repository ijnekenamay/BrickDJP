#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <array>

namespace djplayer::audio {

// Real-time pitch shifter / time stretcher using WSOLA (Waveform Similarity Overlap-Add)
// Designed for DJ use: key shift (±7 semitones) + master tempo (time stretch at tempo ≠ 0)
// Zero heap allocation after construction, lock-free, real-time safe.

class PitchShifter {
public:
    // Maximum pitch shift ratio (2^(7/12) ≈ 1.5 for +7 semitones)
    static constexpr float kMaxPitchRatio = 1.5f;
    static constexpr float kMinPitchRatio = 0.666667f;  // 2^(-7/12)

    // Constructor
    // sample_rate: engine sample rate (48kHz)
    // max_frames: maximum frames to process per render call (for buffer sizing)
    explicit PitchShifter(std::uint32_t sample_rate = 48'000, std::size_t max_frames = 4096);
    ~PitchShifter() = default;

    PitchShifter(const PitchShifter&) = delete;
    PitchShifter& operator=(const PitchShifter&) = delete;

    // Reset internal state (call on track load/seek)
    void reset() noexcept;

    // Set pitch shift in semitones (-7 to +7)
    void setPitchSemitones(int8_t semitones) noexcept;

    // Set tempo ratio (1.0 = normal, 0.5 = half speed, 2.0 = double speed)
    // When master_tempo=true, this stretches time without pitch change
    // When master_tempo=false, this changes both pitch and tempo (vinyl mode)
    void setTempoRatio(float tempo_ratio, bool master_tempo) noexcept;

    // Get current effective pitch ratio (combines key shift + master tempo)
    [[nodiscard]] float effectivePitchRatio() const noexcept { return effective_pitch_ratio_; }

    // Get current effective tempo ratio
    [[nodiscard]] float effectiveTempoRatio() const noexcept { return effective_tempo_ratio_; }

    // Process audio: input -> output
    // frames: number of input frames to consume
    // Returns: number of output frames produced
    // Can process in-place (input == output)
    std::size_t process(const float* input, float* output, std::size_t frames, std::uint8_t channels) noexcept;

    // Get latency in frames (for compensation)
    [[nodiscard]] std::size_t latencyFrames() const noexcept { return latency_frames_; }

private:
    // WSOLA parameters
    static constexpr std::size_t kWindowMs = 30;           // 30ms analysis window
    static constexpr std::size_t kHopMs = 10;              // 10ms hop size
    static constexpr std::size_t kMaxSearchMs = 15;        // ±15ms search range
    static constexpr std::size_t kOverlapMs = 10;          // 10ms crossfade overlap

    std::uint32_t sample_rate_;
    std::size_t window_frames_;
    std::size_t hop_frames_;
    std::size_t search_frames_;
    std::size_t overlap_frames_;
    std::size_t max_input_frames_;

    // Circular buffers for overlap-add
    std::vector<float> input_buffer_;
    std::vector<float> output_buffer_;
    std::vector<float> overlap_buffer_;  // For crossfade

    std::size_t input_write_pos_ = 0;
    std::size_t output_read_pos_ = 0;
    std::size_t output_write_pos_ = 0;

    // Pitch/tempo control
    float pitch_semitones_ = 0.0f;
    float tempo_ratio_ = 1.0f;
    bool master_tempo_ = true;

    // Effective ratios (updated when pitch/tempo changes)
    float effective_pitch_ratio_ = 1.0f;  // Output pitch / input pitch
    float effective_tempo_ratio_ = 1.0f;  // Output tempo / input tempo

    // Synthesis position (fractional)
    double synth_pos_ = 0.0;  // Position in input buffer (frames)
    double synth_step_ = 1.0; // Step per output frame

    // Latency compensation
    std::size_t latency_frames_ = 0;

    // Hann window for overlap-add
    std::vector<float> window_;

    void updateRatios() noexcept;
    void ensureCapacity(std::size_t frames) noexcept;
    std::size_t findBestMatch(const float* input, std::size_t nominal_pos, std::size_t search_range) const noexcept;
    void overlapAdd(float* output, const float* input, std::size_t frames) noexcept;
};

}  // namespace djplayer::audio