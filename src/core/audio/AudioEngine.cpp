#include "core/audio/AudioEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace djplayer::audio {
namespace {

inline float dbToLinear(float db) noexcept {
    return std::pow(10.0f, db / 20.0f);
}

}  // namespace

AudioEngine::AudioEngine(std::size_t ring_capacity)
    : ring_buffer_(ring_capacity),
      pitch_shifter_(48'000, 4096),
      pitch_input_buffer_(8192 * 2),
      pitch_output_buffer_(8192 * 2) {
    updatePitchShifter();
}

bool AudioEngine::enqueueCommand(const domain::DeckCommand& cmd) noexcept {
    return command_queue_.tryPush(cmd);
}

std::size_t AudioEngine::writePcm(const float* interleaved, std::size_t frames) noexcept {
    return ring_buffer_.write(interleaved, frames);
}

std::size_t AudioEngine::ringBufferWritableFrames() const noexcept {
    return ring_buffer_.writableFrames();
}

void AudioEngine::clearPcm() noexcept {
    ring_buffer_.clear();
    sub_frame_pos_ = 0.0;
    last_sample_left_ = 0.0f;
    last_sample_right_ = 0.0f;
}

domain::DeckStateSnapshot AudioEngine::readSnapshot() noexcept {
    return state_buffer_.read();
}

// Check if enough audio data is buffered to start playback (SPEC A1: <1s to playable)
// Requires minimum prebuffer frames (2 seconds @ 48kHz) to ensure smooth start
bool AudioEngine::isReadyToPlay() const noexcept {
    return ring_buffer_.readableFrames() >= kMinPrebufferFrames;
}

void AudioEngine::setOutputGainDb(float db) noexcept {
    const float clamped_db = std::clamp(db, -12.0f, 0.0f);
    output_gain_linear_ = dbToLinear(clamped_db);
}

void AudioEngine::renderCallback(void* user,
                                 float* interleaved_out,
                                 std::size_t frames) noexcept {
    if (user != nullptr) {
        static_cast<AudioEngine*>(user)->render(interleaved_out, frames);
    } else if (interleaved_out != nullptr) {
        std::memset(interleaved_out, 0, frames * 2 * sizeof(float));
    }
}

void AudioEngine::updatePitchShifter() noexcept {
    pitch_shifter_.setPitchSemitones(deck_.keyShiftSemitones());
    pitch_shifter_.setTempoRatio(static_cast<float>(deck_.effectivePlaybackRate()), deck_.masterTempoEnabled());
}

// Check if pitch shifting is needed (non-unity pitch ratio or master tempo with tempo != 1.0)
[[nodiscard]] bool AudioEngine::needsPitchShifting() const noexcept {
    if (deck_.keyShiftSemitones() != 0) return true;
    if (deck_.masterTempoEnabled() && std::abs(deck_.effectivePlaybackRate() - 1.0) > 1e-6) return true;
    return false;
}

void AudioEngine::render(float* interleaved_out, std::size_t frames) noexcept {
    if (interleaved_out == nullptr || frames == 0) {
        return;
    }

    // 1. Drain command queue from UI/Input threads (ARC-003)
    domain::DeckCommand cmd;
    while (command_queue_.tryPop(cmd)) {
        deck_.processCommand(cmd);
    }

    // Update pitch shifter parameters if changed
    updatePitchShifter();

    const bool is_playing = deck_.isPlaying();
    constexpr float kFadeStep = 1.0f / static_cast<float>(kFadeSamples);

    // If completely stopped and faded out, output silence and return early
    if (!is_playing && current_fade_gain_ <= 0.0f) {
        std::memset(interleaved_out, 0, frames * 2 * sizeof(float));
        state_buffer_.write(deck_.snapshot());
        return;
    }

    const double rate = deck_.effectivePlaybackRate();
    if (rate <= 0.0) {
        std::memset(interleaved_out, 0, frames * 2 * sizeof(float));
        state_buffer_.write(deck_.snapshot());
        return;
    }

    const bool use_pitch_shifter = needsPitchShifting();

    if (!use_pitch_shifter) {
        // Fast path: direct variable-rate playback (original behavior, zero latency)
        for (std::size_t i = 0; i < frames; ++i) {
            // Update fade gain
            if (is_playing) {
                current_fade_gain_ = std::min(1.0f, current_fade_gain_ + kFadeStep);
            } else {
                current_fade_gain_ = std::max(0.0f, current_fade_gain_ - kFadeStep);
            }

            // Advance source frames by rate
            sub_frame_pos_ += rate;

            while (sub_frame_pos_ >= 1.0) {
                float pair[2];
                if (ring_buffer_.read(pair, 1) == 1) {
                    last_sample_left_ = pair[0];
                    last_sample_right_ = pair[1];
                    sub_frame_pos_ -= 1.0;
                } else {
                    // Buffer underrun / waiting for decoder
                    break;
                }
            }

            const float gain = current_fade_gain_ * output_gain_linear_;
            interleaved_out[i * 2 + 0] = last_sample_left_ * gain;
            interleaved_out[i * 2 + 1] = last_sample_right_ * gain;
        }

        // Advance deck time
        deck_.advanceFrames(frames);
    } else {
        // Pitch shifting path (key shift and/or master tempo)
        // 2. Read from ring buffer at variable rate into pitch input buffer
        std::size_t pitch_input_frames = 0;
        for (std::size_t i = 0; i < frames && pitch_input_frames < pitch_input_buffer_.size() / 2; ++i) {
            // Update fade gain
            if (is_playing) {
                current_fade_gain_ = std::min(1.0f, current_fade_gain_ + kFadeStep);
            } else {
                current_fade_gain_ = std::max(0.0f, current_fade_gain_ - kFadeStep);
            }

            // Advance source frames by rate
            sub_frame_pos_ += rate;

            while (sub_frame_pos_ >= 1.0) {
                float pair[2];
                if (ring_buffer_.read(pair, 1) == 1) {
                    last_sample_left_ = pair[0];
                    last_sample_right_ = pair[1];
                    sub_frame_pos_ -= 1.0;
                } else {
                    // Buffer underrun - output silence
                    last_sample_left_ = 0.0f;
                    last_sample_right_ = 0.0f;
                    break;
                }
            }

            pitch_input_buffer_[pitch_input_frames * 2] = last_sample_left_;
            pitch_input_buffer_[pitch_input_frames * 2 + 1] = last_sample_right_;
            pitch_input_frames++;
        }

        // 3. Process through pitch shifter
        std::size_t pitch_output_frames = 0;
        if (pitch_input_frames > 0) {
            pitch_output_frames = pitch_shifter_.process(
                pitch_input_buffer_.data(),
                pitch_output_buffer_.data(),
                pitch_input_frames,
                2  // stereo
            );
        }

        // 4. Apply gain and write to output
        const float gain = current_fade_gain_ * output_gain_linear_;
        std::size_t out_idx = 0;
        for (std::size_t i = 0; i < frames; ++i) {
            if (out_idx < pitch_output_frames) {
                interleaved_out[i * 2] = pitch_output_buffer_[out_idx * 2] * gain;
                interleaved_out[i * 2 + 1] = pitch_output_buffer_[out_idx * 2 + 1] * gain;
                out_idx++;
            } else {
                // No more pitch-shifted data, output silence
                interleaved_out[i * 2] = 0.0f;
                interleaved_out[i * 2 + 1] = 0.0f;
            }
        }

        // 5. Advance deck time by the number of input frames consumed
        deck_.advanceFrames(static_cast<double>(pitch_input_frames));
    }

    // 6. Publish atomic snapshot for UI thread
    state_buffer_.write(deck_.snapshot());
}

}  // namespace djplayer::audio
