#include "core/audio/AudioResampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace djplayer::audio {
namespace {

inline float interpolateCubic(float p0, float p1, float p2, float p3, float t) noexcept {
    const float a0 = -0.5f * p0 + 1.5f * p1 - 1.5f * p2 + 0.5f * p3;
    const float a1 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
    const float a2 = -0.5f * p0 + 0.5f * p2;
    const float a3 = p1;
    return ((a0 * t + a1) * t + a2) * t + a3;
}

}  // namespace

AudioResampler::AudioResampler() = default;

void AudioResampler::configure(std::uint32_t in_sample_rate,
                               std::uint16_t in_channels,
                               std::uint32_t out_sample_rate,
                               std::uint16_t out_channels) {
    in_rate_ = in_sample_rate > 0 ? in_sample_rate : kEngineSampleRate;
    in_channels_ = in_channels > 0 ? in_channels : 2;
    out_rate_ = out_sample_rate > 0 ? out_sample_rate : kEngineSampleRate;
    out_channels_ = out_channels > 0 ? out_channels : 2;
    ratio_ = static_cast<double>(in_rate_) / static_cast<double>(out_rate_);
    reset();
}

void AudioResampler::reset() noexcept {
    source_pos_ = 0.0;
    std::memset(history_, 0, sizeof(history_));
    history_count_ = 0;
}

std::size_t AudioResampler::estimateOutputFrames(std::size_t in_frames) const noexcept {
    if (ratio_ <= 0.0) {
        return 0;
    }
    return static_cast<std::size_t>(
        std::ceil(static_cast<double>(in_frames) / ratio_)) + 8;
}

std::size_t AudioResampler::process(const float* in_interleaved,
                                    std::size_t in_frames,
                                    std::size_t& consumed_in_frames,
                                    float* out_interleaved,
                                    std::size_t max_out_frames) {
    consumed_in_frames = 0;
    if (in_frames == 0 || max_out_frames == 0 || out_interleaved == nullptr) {
        return 0;
    }

    // Direct path: identical rate and stereo to stereo
    if (in_rate_ == out_rate_ && in_channels_ == 2 && out_channels_ == 2) {
        const std::size_t frames = std::min(in_frames, max_out_frames);
        std::memcpy(out_interleaved, in_interleaved, frames * 2 * sizeof(float));
        consumed_in_frames = frames;
        return frames;
    }

    // Direct path: identical rate and mono to stereo
    if (in_rate_ == out_rate_ && in_channels_ == 1 && out_channels_ == 2) {
        const std::size_t frames = std::min(in_frames, max_out_frames);
        for (std::size_t i = 0; i < frames; ++i) {
            const float s = in_interleaved[i];
            out_interleaved[i * 2 + 0] = s;
            out_interleaved[i * 2 + 1] = s;
        }
        consumed_in_frames = frames;
        return frames;
    }

    // General resampling path
    std::size_t out_frames = 0;

    auto getSample = [this, in_interleaved, in_frames](std::int64_t idx, int ch) -> float {
        if (idx < 0) {
            const int h_idx = static_cast<int>(history_count_ + idx);
            if (h_idx >= 0 && h_idx < history_count_) {
                return history_[h_idx][ch];
            }
            // If beyond history, clamp to oldest known sample
            if (history_count_ > 0) {
                return history_[0][ch];
            }
            // If no history at all, clamp to the first input sample
            if (in_frames > 0) {
                return in_channels_ == 1 ? in_interleaved[0] : in_interleaved[ch];
            }
            return 0.0f;
        }
        if (static_cast<std::size_t>(idx) < in_frames) {
            if (in_channels_ == 1) {
                return in_interleaved[idx];
            }
            return in_interleaved[idx * 2 + ch];
        }
        // Beyond input frames, clamp to last input sample
        const std::size_t last = in_frames - 1;
        if (in_channels_ == 1) {
            return in_interleaved[last];
        }
        return in_interleaved[last * 2 + ch];
    };

    while (out_frames < max_out_frames) {
        const auto idx = static_cast<std::int64_t>(std::floor(source_pos_));
        if (static_cast<std::size_t>(idx + 2) >= in_frames) {
            // Need more future input samples for cubic spline
            break;
        }

        const float frac = static_cast<float>(source_pos_ - static_cast<double>(idx));

        for (int ch = 0; ch < 2; ++ch) {
            const float p0 = getSample(idx - 1, ch);
            const float p1 = getSample(idx, ch);
            const float p2 = getSample(idx + 1, ch);
            const float p3 = getSample(idx + 2, ch);
            out_interleaved[out_frames * 2 + ch] =
                interpolateCubic(p0, p1, p2, p3, frac);
        }

        ++out_frames;
        source_pos_ += ratio_;
    }

    // Determine how many input frames can be fully consumed
    const auto consumed_idx = static_cast<std::int64_t>(std::floor(source_pos_));
    if (consumed_idx > 0) {
        const auto to_consume = std::min(static_cast<std::size_t>(consumed_idx), in_frames);
        consumed_in_frames = to_consume;

        // Update history with the last up to 4 consumed frames
        const std::size_t copy_count = std::min(to_consume, static_cast<std::size_t>(4));
        const std::size_t start_idx = to_consume - copy_count;

        for (std::size_t i = 0; i < copy_count; ++i) {
            const std::size_t src_i = start_idx + i;
            if (in_channels_ == 1) {
                const float s = in_interleaved[src_i];
                history_[i][0] = s;
                history_[i][1] = s;
            } else {
                history_[i][0] = in_interleaved[src_i * 2 + 0];
                history_[i][1] = in_interleaved[src_i * 2 + 1];
            }
        }
        history_count_ = static_cast<int>(copy_count);
        source_pos_ -= static_cast<double>(to_consume);
    }

    return out_frames;
}

}  // namespace djplayer::audio
