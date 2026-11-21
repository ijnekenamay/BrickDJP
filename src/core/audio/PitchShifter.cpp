#include "core/audio/PitchShifter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace djplayer::audio {

PitchShifter::PitchShifter(std::uint32_t sample_rate, std::size_t max_frames)
    : sample_rate_(sample_rate) {
    // Calculate frame counts from ms
    window_frames_ = (sample_rate_ * kWindowMs) / 1000;
    hop_frames_ = (sample_rate_ * kHopMs) / 1000;
    search_frames_ = (sample_rate_ * kMaxSearchMs) / 1000;
    overlap_frames_ = (sample_rate_ * kOverlapMs) / 1000;
    max_input_frames_ = max_frames * 2;  // Allow for tempo expansion

    // Ensure window size is even for symmetry
    if (window_frames_ % 2 != 0) window_frames_++;

    // Pre-compute Hann window
    window_.resize(window_frames_);
    for (std::size_t i = 0; i < window_frames_; ++i) {
        window_[i] = 0.5f * (1.0f - std::cos(2.0f * M_PI * i / (window_frames_ - 1)));
    }

    // Allocate circular buffers (power of 2 for fast modulo)
    std::size_t buffer_size = 1;
    while (buffer_size < window_frames_ + max_input_frames_ + search_frames_ + hop_frames_) {
        buffer_size <<= 1;
    }

    input_buffer_.assign(buffer_size * 2, 0.0f);    // Stereo
    output_buffer_.assign(buffer_size * 2, 0.0f);   // Stereo
    overlap_buffer_.assign(overlap_frames_ * 2, 0.0f); // Stereo overlap

    updateRatios();
    reset();
}

void PitchShifter::reset() noexcept {
    input_write_pos_ = 0;
    output_read_pos_ = 0;
    output_write_pos_ = 0;
    synth_pos_ = 0.0;
    std::fill(input_buffer_.begin(), input_buffer_.end(), 0.0f);
    std::fill(output_buffer_.begin(), output_buffer_.end(), 0.0f);
    std::fill(overlap_buffer_.begin(), overlap_buffer_.end(), 0.0f);

    // Latency ≈ 1.5 * window_frames_ (analysis + synthesis delay)
    latency_frames_ = window_frames_ + hop_frames_;
}

void PitchShifter::setPitchSemitones(int8_t semitones) noexcept {
    pitch_semitones_ = static_cast<float>(std::clamp<int>(semitones, -7, 7));
    updateRatios();
}

void PitchShifter::setTempoRatio(float tempo_ratio, bool master_tempo) noexcept {
    tempo_ratio_ = std::clamp(tempo_ratio, 0.25f, 4.0f);  // ±2 octaves tempo range
    master_tempo_ = master_tempo;
    updateRatios();
}

void PitchShifter::updateRatios() noexcept {
    // Pitch ratio from semitones: 2^(semitones/12)
    float pitch_ratio = std::pow(2.0f, pitch_semitones_ / 12.0f);

    if (master_tempo_) {
        // Master Tempo ON: time stretch without pitch change
        // Output tempo = input tempo * tempo_ratio
        // Output pitch = input pitch (corrected)
        effective_tempo_ratio_ = tempo_ratio_;
        effective_pitch_ratio_ = pitch_ratio;  // Key shift only
        synth_step_ = 1.0 / (tempo_ratio_ * pitch_ratio);  // Input frames per output frame
    } else {
        // Master Tempo OFF: vinyl mode (pitch follows tempo)
        // Output tempo = input tempo * tempo_ratio
        // Output pitch = input pitch * tempo_ratio * pitch_ratio
        effective_tempo_ratio_ = tempo_ratio_;
        effective_pitch_ratio_ = pitch_ratio * tempo_ratio_;
        synth_step_ = 1.0 / tempo_ratio_;  // Input frames per output frame
    }

    // Clamp to safe range
    effective_pitch_ratio_ = std::clamp(effective_pitch_ratio_, kMinPitchRatio, kMaxPitchRatio);
}

void PitchShifter::ensureCapacity(std::size_t frames) noexcept {
    // Buffers are pre-allocated to max size in constructor
    (void)frames;  // Unused, capacity is fixed
}

std::size_t PitchShifter::findBestMatch(const float* input, std::size_t nominal_pos, std::size_t search_range) const noexcept {
    const std::size_t buffer_mask = input_buffer_.size() / 2 - 1;

    // Search range around nominal position
    std::size_t best_offset = 0;
    float best_corr = -1.0f;

    const std::size_t start = (nominal_pos + buffer_mask + 1 - search_range) & buffer_mask;

    // Linear search (could be optimized with FFT-based correlation)
    for (std::size_t offset = 0; offset <= 2 * search_range; ++offset) {
        std::size_t pos = (start + offset) & buffer_mask;

        // Compute normalized cross-correlation
        float corr = 0.0f;
        float energy_ref = 0.0f;
        float energy_test = 0.0f;

        for (std::size_t i = 0; i < window_frames_; ++i) {
            std::size_t ref_idx = (nominal_pos + i) & buffer_mask;
            std::size_t test_idx = (pos + i) & buffer_mask;

            // Sum both channels for correlation
            float ref_l = input[ref_idx * 2];
            float ref_r = input[ref_idx * 2 + 1];
            float test_l = input[test_idx * 2];
            float test_r = input[test_idx * 2 + 1];

            float ref = (ref_l + ref_r) * 0.5f;
            float test = (test_l + test_r) * 0.5f;

            corr += ref * test * window_[i];
            energy_ref += ref * ref * window_[i];
            energy_test += test * test * window_[i];
        }

        if (energy_ref > 1e-6f && energy_test > 1e-6f) {
            corr /= std::sqrt(energy_ref * energy_test);
            if (corr > best_corr) {
                best_corr = corr;
                best_offset = offset;
            }
        }
    }

    // Convert offset to actual position
    std::size_t best_pos = (start + best_offset) & buffer_mask;
    return best_pos;
}

void PitchShifter::overlapAdd(float* output, const float* input, std::size_t frames) noexcept {
    // Crossfade overlap_frames_ with existing overlap buffer
    const std::size_t overlap = std::min(frames, overlap_frames_);

    for (std::size_t i = 0; i < overlap; ++i) {
        float fade_in = static_cast<float>(i) / overlap_frames_;
        float fade_out = 1.0f - fade_in;

        // Stereo
        output[i * 2] = output[i * 2] * fade_out + input[i * 2] * fade_in + overlap_buffer_[i * 2];
        output[i * 2 + 1] = output[i * 2 + 1] * fade_out + input[i * 2 + 1] * fade_in + overlap_buffer_[i * 2 + 1];
    }

    // Copy remaining frames
    for (std::size_t i = overlap; i < frames; ++i) {
        output[i * 2] = input[i * 2];
        output[i * 2 + 1] = input[i * 2 + 1];
    }

    // Save last overlap_frames_ for next crossfade
    std::size_t save_start = (frames > overlap_frames_) ? frames - overlap_frames_ : 0;
    std::size_t save_len = std::min(overlap_frames_, frames - save_start);

    for (std::size_t i = 0; i < save_len; ++i) {
        overlap_buffer_[i * 2] = input[(save_start + i) * 2];
        overlap_buffer_[i * 2 + 1] = input[(save_start + i) * 2 + 1];
    }

    // Clear remaining overlap buffer
    for (std::size_t i = save_len; i < overlap_frames_; ++i) {
        overlap_buffer_[i * 2] = 0.0f;
        overlap_buffer_[i * 2 + 1] = 0.0f;
    }
}

std::size_t PitchShifter::process(const float* input, float* output, std::size_t frames, std::uint8_t channels) noexcept {
    if (frames == 0 || channels == 0) return 0;

    // For mono input, duplicate to stereo
    const bool is_mono = (channels == 1);
    const std::size_t buffer_mask = input_buffer_.size() / 2 - 1;

    // 1. Write input to circular buffer
    for (std::size_t i = 0; i < frames; ++i) {
        float l = input[is_mono ? i : i * 2];
        float r = is_mono ? l : input[i * 2 + 1];

        input_buffer_[input_write_pos_ * 2] = l;
        input_buffer_[input_write_pos_ * 2 + 1] = r;
        input_write_pos_ = (input_write_pos_ + 1) & buffer_mask;
    }

    // 2. Calculate how many output frames we can produce
    // Available input ahead of synthesis position
    double available_input = (input_write_pos_ + buffer_mask + 1 - synth_pos_) * 1.0;
    if (available_input < 0) available_input += buffer_mask + 1;

    // Maximum output frames we can produce
    std::size_t max_output = static_cast<std::size_t>(available_input / synth_step_);
    max_output = std::min(max_output, frames);

    if (max_output == 0) return 0;

    // 3. WSOLA synthesis
    // We'll synthesize directly into output buffer using overlap-add
    std::size_t out_frames = 0;

    for (std::size_t out_idx = 0; out_idx < max_output; ++out_idx) {
        // Current synthesis position (fractional)
        std::size_t nominal_pos = static_cast<std::size_t>(synth_pos_) & buffer_mask;
        float frac = static_cast<float>(synth_pos_ - std::floor(synth_pos_));

        // Find best matching position in search range
        std::size_t best_pos = findBestMatch(
            input_buffer_.data(),
            nominal_pos,
            search_frames_
        );

        // Copy window_frames_ from best_pos with fractional interpolation
        // For simplicity, use linear interpolation between frames
        std::size_t frame_idx = best_pos;
        float* out_ptr = &output[out_idx * 2];

        // Read one frame with linear interpolation
        std::size_t next_frame = (frame_idx + 1) & buffer_mask;

        float l0 = input_buffer_[frame_idx * 2];
        float r0 = input_buffer_[frame_idx * 2 + 1];
        float l1 = input_buffer_[next_frame * 2];
        float r1 = input_buffer_[next_frame * 2 + 1];

        out_ptr[0] = l0 + (l1 - l0) * frac;
        out_ptr[1] = r0 + (r1 - r0) * frac;

        // Advance synthesis position
        synth_pos_ += synth_step_;
        out_frames++;
    }

    // 4. Apply overlap-add for smooth transitions (simplified)
    // In full WSOLA, we'd overlap-add windows. Here we just crossfade at hop boundaries.
    if (out_frames > 0) {
        // Simple crossfade at buffer boundary
        std::size_t crossfade = std::min(overlap_frames_, out_frames);
        for (std::size_t i = 0; i < crossfade; ++i) {
            float fade = static_cast<float>(i) / overlap_frames_;
            std::size_t idx = out_frames - crossfade + i;
            output[idx * 2] = output[idx * 2] * fade + overlap_buffer_[i * 2] * (1.0f - fade);
            output[idx * 2 + 1] = output[idx * 2 + 1] * fade + overlap_buffer_[i * 2 + 1] * (1.0f - fade);
        }
    }

    // Save tail for next crossfade
    if (out_frames > overlap_frames_) {
        for (std::size_t i = 0; i < overlap_frames_; ++i) {
            std::size_t idx = out_frames - overlap_frames_ + i;
            overlap_buffer_[i * 2] = output[idx * 2];
            overlap_buffer_[i * 2 + 1] = output[idx * 2 + 1];
        }
    } else {
        for (std::size_t i = 0; i < out_frames; ++i) {
            overlap_buffer_[i * 2] = output[i * 2];
            overlap_buffer_[i * 2 + 1] = output[i * 2 + 1];
        }
        for (std::size_t i = out_frames; i < overlap_frames_; ++i) {
            overlap_buffer_[i * 2] = 0.0f;
            overlap_buffer_[i * 2 + 1] = 0.0f;
        }
    }

    return out_frames;
}

}  // namespace djplayer::audio