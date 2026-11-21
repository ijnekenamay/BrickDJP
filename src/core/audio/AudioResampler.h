#pragma once

#include "core/audio/AudioFormat.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace djplayer::audio {

// Streaming audio resampler and channel converter (FMT-001, FMT-007, FMT-008).
// Converts arbitrary source PCM (e.g. 44.1kHz mono/stereo, 96kHz stereo) into
// the standard engine format (48kHz float32 stereo).
// Uses Catmull-Rom cubic spline interpolation for high-quality audio reproduction
// without large filter latency or heavy CPU consumption.
class AudioResampler {
public:
    AudioResampler();
    ~AudioResampler() = default;

    // Configures the resampler for source parameters.
    // Destination defaults to 48kHz stereo.
    void configure(std::uint32_t in_sample_rate,
                   std::uint16_t in_channels,
                   std::uint32_t out_sample_rate = kEngineSampleRate,
                   std::uint16_t out_channels = static_cast<std::uint16_t>(kChannelCount));

    // Resets filter history (call upon seek).
    void reset() noexcept;

    // Returns required output frame capacity for a given input frame count.
    [[nodiscard]] std::size_t estimateOutputFrames(std::size_t in_frames) const noexcept;

    // Processes `in_frames` and writes up to `max_out_frames` into `out_interleaved`.
    // `consumed_in_frames` reports how many input frames were consumed.
    // Returns the number of output frames written.
    std::size_t process(const float* in_interleaved,
                        std::size_t in_frames,
                        std::size_t& consumed_in_frames,
                        float* out_interleaved,
                        std::size_t max_out_frames);

    [[nodiscard]] std::uint32_t inputSampleRate() const noexcept { return in_rate_; }
    [[nodiscard]] std::uint16_t inputChannels() const noexcept { return in_channels_; }
    [[nodiscard]] std::uint32_t outputSampleRate() const noexcept { return out_rate_; }
    [[nodiscard]] std::uint16_t outputChannels() const noexcept { return out_channels_; }

private:
    std::uint32_t in_rate_{kEngineSampleRate};
    std::uint16_t in_channels_{2};
    std::uint32_t out_rate_{kEngineSampleRate};
    std::uint16_t out_channels_{2};
    double ratio_{1.0};          // in_rate / out_rate
    double source_pos_{0.0};      // Sub-sample position in input frames

    // Ring buffer of recent stereo input samples for 4-point cubic interpolation
    // Each entry is a stereo pair (L, R)
    float history_[4][2]{};
    int history_count_{0};
};

}  // namespace djplayer::audio
