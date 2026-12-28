#pragma once

#include "audio/RateResampler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace brickdjp {

// Streaming float sample-rate converter to 48 kHz stereo, replacing
// SDL AudioStream (unknown-quality resampler + 16-bit intermediate).
// 64-tap Blackman windowed sinc, cutoff scaled for downsampling.
// 48 kHz stereo input passes through bit-exact.
class SrcStream {
public:
    static constexpr uint32_t kOutputRate = 48000;

    void reset(uint32_t inputRate, uint32_t channels) {
        inputRate_ = inputRate ? inputRate : kOutputRate;
        channels_ = channels ? channels : 2;
        // Polyphase coefficient table: computing coefficients per
        // output frame cost ~40 points of render_pct on Cortex-A53.
        const float ratio = static_cast<float>(inputRate_) / kOutputRate;
        phaseTable_.resize(kPhases * RateResampler::kTaps);
        std::array<float, RateResampler::kTaps> coeffs{};
        for (int phase = 0; phase < kPhases; ++phase) {
            RateResampler::coefficients(
                static_cast<float>(phase) / kPhases, ratio, coeffs);
            std::copy(coeffs.begin(), coeffs.end(),
                      phaseTable_.begin() + phase * RateResampler::kTaps);
        }
        clear();
    }

    void clear() {
        history_.clear();
        historyStart_ = 0;   // input frame index of history_[0]
        inputFrames_ = 0;    // total input frames received
        outputFrames_ = 0;   // total output frames produced
        flushed_ = false;
    }

    void put(const int16_t* samples, std::size_t frames) {
        history_.reserve(history_.size() + frames * 2);
        for (std::size_t i = 0; i < frames; ++i) {
            const float left = samples[i * channels_] / 32768.0f;
            const float right = channels_ > 1
                ? samples[i * channels_ + 1] / 32768.0f : left;
            history_.push_back(left);
            history_.push_back(right);
        }
        inputFrames_ += frames;
    }

    void flush() { flushed_ = true; }

    // Output frames producible now (needs +32 input frames of
    // lookahead unless flushed).
    std::size_t available() const {
        const double ratio = static_cast<double>(inputRate_) / kOutputRate;
        double limit;
        if (flushed_) {
            limit = static_cast<double>(inputFrames_) / ratio;
        } else {
            if (inputFrames_ <= 32) return 0;
            limit = static_cast<double>(inputFrames_ - 32) / ratio;
        }
        // Flushed: round up so the final partial frame is emitted;
        // loop boundaries depend on reaching the exact frame count.
        const auto total = static_cast<uint64_t>(
            flushed_ ? std::ceil(limit - 1e-9) : std::floor(limit + 1e-9));
        return total > outputFrames_
            ? static_cast<std::size_t>(total - outputFrames_) : 0;
    }

    std::size_t get(float* out, std::size_t maxFrames) {
        const std::size_t count = std::min(maxFrames, available());
        const double ratio = static_cast<double>(inputRate_) / kOutputRate;
        const bool passthrough = inputRate_ == kOutputRate;
        for (std::size_t i = 0; i < count; ++i) {
            const double pos = static_cast<double>(outputFrames_ + i) * ratio;
            if (passthrough) {
                const auto index = static_cast<uint64_t>(outputFrames_ + i);
                out[i * 2] = sampleAt(index, 0);
                out[i * 2 + 1] = sampleAt(index, 1);
                continue;
            }
            const auto base = static_cast<int64_t>(std::floor(pos));
            const double phasePos =
                (pos - static_cast<double>(base)) * kPhases;
            const int phase = static_cast<int>(phasePos) & (kPhases - 1);
            const float phaseFrac =
                static_cast<float>(phasePos - std::floor(phasePos));
            const float* coeffsA =
                phaseTable_.data() + phase * RateResampler::kTaps;
            const float* coeffsB = phaseTable_.data() +
                ((phase + 1) & (kPhases - 1)) * RateResampler::kTaps;
            float left = 0.0f;
            float right = 0.0f;
            for (int tap = 0; tap < RateResampler::kTaps; ++tap) {
                const int64_t index = base + RateResampler::kFirstTap + tap;
                if (index < 0 ||
                    index >= static_cast<int64_t>(inputFrames_)) continue;
                const float c = coeffsA[tap] +
                    (coeffsB[tap] - coeffsA[tap]) * phaseFrac;
                left += c * sampleAt(static_cast<uint64_t>(index), 0);
                right += c * sampleAt(static_cast<uint64_t>(index), 1);
            }
            out[i * 2] = left;
            out[i * 2 + 1] = right;
        }
        outputFrames_ += count;
        trimHistory();
        return count;
    }

private:
    float sampleAt(uint64_t frame, int channel) const {
        if (frame < historyStart_) return 0.0f;
        const std::size_t offset =
            static_cast<std::size_t>(frame - historyStart_) * 2 + channel;
        return offset < history_.size() ? history_[offset] : 0.0f;
    }

    void trimHistory() {
        const double ratio = static_cast<double>(inputRate_) / kOutputRate;
        const double nextPos = static_cast<double>(outputFrames_) * ratio;
        if (nextPos < 64.0 || history_.size() < 32768) return;
        const auto keepFrom = static_cast<uint64_t>(nextPos) - 32;
        if (keepFrom <= historyStart_) return;
        const std::size_t drop =
            static_cast<std::size_t>(keepFrom - historyStart_);
        if (drop * 2 >= history_.size()) {
            history_.clear();
        } else {
            history_.erase(history_.begin(),
                           history_.begin() + static_cast<std::ptrdiff_t>(drop * 2));
        }
        historyStart_ = keepFrom;
    }

    static constexpr int kPhases = 1024;
    std::vector<float> phaseTable_;
    uint32_t inputRate_ = kOutputRate;
    uint32_t channels_ = 2;
    std::vector<float> history_;
    uint64_t historyStart_ = 0;
    uint64_t inputFrames_ = 0;
    uint64_t outputFrames_ = 0;
    bool flushed_ = false;
};

}  // namespace brickdjp
