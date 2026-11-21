#include "core/analysis/WaveformPyramid.h"

#include <algorithm>
#include <cmath>

namespace djplayer::analysis {

WaveformPyramid::WaveformPyramid() = default;

void WaveformPyramid::clear() noexcept {
    base_peaks_.clear();
    total_frames_ = 0;
    pending_frames_ = 0;
    pending_min_ = 0.0f;
    pending_max_ = 0.0f;
}

void WaveformPyramid::generate(const float* pcm,
                              std::size_t frames,
                              std::uint16_t channels,
                              std::uint32_t sample_rate) {
    clear();
    sample_rate_ = sample_rate > 0 ? sample_rate : 48'000;
    appendFrames(pcm, frames, channels);
}

void WaveformPyramid::appendFrames(const float* pcm,
                                  std::size_t frames,
                                  std::uint16_t channels) {
    if (pcm == nullptr || frames == 0 || channels == 0) {
        return;
    }

    total_frames_ += frames;

    for (std::size_t f = 0; f < frames; ++f) {
        float sample_min = 0.0f;
        float sample_max = 0.0f;

        if (channels == 1) {
            const float s = pcm[f];
            if (s < 0.0f) {
                sample_min = s;
            } else {
                sample_max = s;
            }
        } else {
            const float left = pcm[f * channels + 0];
            const float right = pcm[f * channels + 1];
            sample_min = std::min(0.0f, std::min(left, right));
            sample_max = std::max(0.0f, std::max(left, right));
        }

        pending_min_ = std::min(pending_min_, sample_min);
        pending_max_ = std::max(pending_max_, sample_max);
        ++pending_frames_;

        if (pending_frames_ >= kBaseSamplesPerPeak) {
            base_peaks_.push_back(WaveformPeak{
                std::clamp(pending_min_, -1.0f, 0.0f),
                std::clamp(pending_max_, 0.0f, 1.0f)});
            pending_frames_ = 0;
            pending_min_ = 0.0f;
            pending_max_ = 0.0f;
        }
    }
}

WaveformPeak WaveformPyramid::peakAtFrame(std::uint64_t frame) const noexcept {
    if (base_peaks_.empty() || frame >= total_frames_) {
        return WaveformPeak{0.0f, 0.0f};
    }
    const std::size_t index = static_cast<std::size_t>(frame / kBaseSamplesPerPeak);
    if (index >= base_peaks_.size()) {
        return base_peaks_.back();
    }
    return base_peaks_[index];
}

void WaveformPyramid::extractOverview(WaveformPeak* out_peaks,
                                     std::size_t target_count) const {
    if (out_peaks == nullptr || target_count == 0) {
        return;
    }

    if (base_peaks_.empty() || total_frames_ == 0) {
        for (std::size_t i = 0; i < target_count; ++i) {
            out_peaks[i] = WaveformPeak{0.0f, 0.0f};
        }
        return;
    }

    const double peaks_per_target =
        static_cast<double>(base_peaks_.size()) / static_cast<double>(target_count);

    for (std::size_t i = 0; i < target_count; ++i) {
        const auto start_idx = static_cast<std::size_t>(i * peaks_per_target);
        const auto end_idx = std::min(
            base_peaks_.size() - 1,
            static_cast<std::size_t>((i + 1) * peaks_per_target));

        float min_v = 0.0f;
        float max_v = 0.0f;
        for (std::size_t b = start_idx; b <= end_idx; ++b) {
            min_v = std::min(min_v, base_peaks_[b].min_val);
            max_v = std::max(max_v, base_peaks_[b].max_val);
        }

        out_peaks[i] = WaveformPeak{min_v, max_v};
    }
}

void WaveformPyramid::extractEnlarged(std::int64_t center_frame,
                                    std::size_t window_frames,
                                    WaveformPeak* out_peaks,
                                    std::size_t target_count) const {
    if (out_peaks == nullptr || target_count == 0) {
        return;
    }

    if (base_peaks_.empty() || total_frames_ == 0 || window_frames == 0) {
        for (std::size_t i = 0; i < target_count; ++i) {
            out_peaks[i] = WaveformPeak{0.0f, 0.0f};
        }
        return;
    }

    const double frames_per_pixel =
        static_cast<double>(window_frames) / static_cast<double>(target_count);
    const auto half_window = static_cast<std::int64_t>(window_frames / 2);
    const std::int64_t window_start_frame = center_frame - half_window;

    for (std::size_t i = 0; i < target_count; ++i) {
        const auto start_f =
            window_start_frame + static_cast<std::int64_t>(i * frames_per_pixel);
        const auto end_f =
            window_start_frame + static_cast<std::int64_t>((i + 1) * frames_per_pixel);

        if (end_f <= 0 || start_f >= static_cast<std::int64_t>(total_frames_)) {
            // Outside track bounds
            out_peaks[i] = WaveformPeak{0.0f, 0.0f};
            continue;
        }

        const auto clamped_start = std::max<std::int64_t>(0, start_f);
        const auto clamped_end =
            std::min<std::int64_t>(static_cast<std::int64_t>(total_frames_ - 1), end_f);

        const auto start_peak_idx =
            static_cast<std::size_t>(clamped_start / kBaseSamplesPerPeak);
        const auto end_peak_idx = std::min(
            base_peaks_.size() - 1,
            static_cast<std::size_t>(clamped_end / kBaseSamplesPerPeak));

        float min_v = 0.0f;
        float max_v = 0.0f;
        for (std::size_t b = start_peak_idx; b <= end_peak_idx; ++b) {
            min_v = std::min(min_v, base_peaks_[b].min_val);
            max_v = std::max(max_v, base_peaks_[b].max_val);
        }

        out_peaks[i] = WaveformPeak{min_v, max_v};
    }
}

}  // namespace djplayer::analysis
