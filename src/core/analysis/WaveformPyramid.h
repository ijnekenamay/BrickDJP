#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace djplayer::analysis {

// Peak amplitude representing min and max bounds of audio waveform.
struct WaveformPeak {
    float min_val{0.0f};  // In [-1.0f, 0.0f]
    float max_val{0.0f};  // In [0.0f, 1.0f]
};

// Multi-resolution waveform peak pyramid (DJPLAYER_SPEC §8.4, WAV-001..WAV-003).
// Pure C++17, zero SDL dependency.
// Base resolution is 150 peaks/sec (320 frames/peak @ 48kHz).
class WaveformPyramid {
public:
    static constexpr std::uint32_t kBaseSamplesPerPeak = 320;  // 150 peaks/sec @ 48kHz (WAV-001)

    WaveformPyramid();
    ~WaveformPyramid() = default;

    // Generates pyramid from interleaved float PCM (mono or stereo).
    void generate(const float* pcm,
                  std::size_t frames,
                  std::uint16_t channels,
                  std::uint32_t sample_rate = 48'000);

    // Appends incremental frames (for streaming decoder loading).
    void appendFrames(const float* pcm,
                      std::size_t frames,
                      std::uint16_t channels);

    void clear() noexcept;

    [[nodiscard]] bool empty() const noexcept { return base_peaks_.empty(); }
    [[nodiscard]] std::size_t totalFrames() const noexcept { return total_frames_; }
    [[nodiscard]] std::uint32_t sampleRate() const noexcept { return sample_rate_; }
    [[nodiscard]] std::size_t basePeakCount() const noexcept { return base_peaks_.size(); }

    // Evaluates a single peak around a given frame.
    [[nodiscard]] WaveformPeak peakAtFrame(std::uint64_t frame) const noexcept;

    // Fills `target_count` peaks covering the entire track for Overview waveform (WAV-002).
    void extractOverview(WaveformPeak* out_peaks, std::size_t target_count) const;

    // Fills `target_count` peaks centered at `center_frame` for Enlarged waveform (WAV-003).
    // `window_frames` specifies the duration in frames displayed across `target_count` pixels.
    void extractEnlarged(std::int64_t center_frame,
                         std::size_t window_frames,
                         WaveformPeak* out_peaks,
                         std::size_t target_count) const;

private:
    std::vector<WaveformPeak> base_peaks_;
    std::size_t total_frames_{0};
    std::uint32_t sample_rate_{48'000};

    // Incremental accumulator state
    std::size_t pending_frames_{0};
    float pending_min_{0.0f};
    float pending_max_{0.0f};
};

}  // namespace djplayer::analysis
