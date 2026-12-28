#pragma once

#include "audio/TimeStretch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace brickdjp {

// Phase 4 multi-resolution stretch: Linkwitz-Riley crossover at
// 200 Hz; the low band runs a long-window stretcher (8192/2048) for
// bass phase coherence on club systems, the high band a short one
// (2048/512) so attacks stay tight. Same streaming API as
// TimeStretcher. Transient grains live on the high band only.
class MultiResStretcher {
public:
    MultiResStretcher() : low_(8192, 2048), high_(2048, 1024) {
        low_.setTransientLayerEnabled(false);
        clear();
    }

    // Disabled (default): single 4096/1024 path, the Phase 0-3
    // configuration inside the CPU budget. Enabled: band split,
    // about +60% stretch CPU on host measurement.
    void setEnabled(bool enabled) {
        if (enabled == enabled_) return;
        enabled_ = enabled;
        clear();
    }
    bool enabled() const { return enabled_; }

    void clear() {
        single_.clear();
        low_.clear();
        high_.clear();
        for (auto& state : lpState_) state = {};
        for (auto& state : hpState_) state = {};
    }

    void setTempo(double tempo) {
        single_.setTempo(tempo);
        low_.setTempo(tempo);
        high_.setTempo(tempo);
    }

    void setPitchSemitones(double semitones) {
        single_.setPitchSemitones(semitones);
        low_.setPitchSemitones(semitones);
        high_.setPitchSemitones(semitones);
    }

    std::size_t contextFrames() const {
        return enabled_
            ? std::max(low_.contextFrames(), high_.contextFrames())
            : single_.contextFrames();
    }

    void putSamples(const float* interleaved, std::size_t frames) {
        if (!enabled_) {
            single_.putSamples(interleaved, frames);
            return;
        }
        lowBuffer_.resize(frames * 2);
        highBuffer_.resize(frames * 2);
        for (std::size_t i = 0; i < frames; ++i) {
            for (int channel = 0; channel < 2; ++channel) {
                const float input = interleaved[i * 2 + channel];
                const float low = biquad(lpState_[channel], input, true);
                const float high = biquad(hpState_[channel], input, false);
                lowBuffer_[i * 2 + channel] = low;
                highBuffer_[i * 2 + channel] = high;
            }
        }
        low_.putSamples(lowBuffer_.data(), frames);
        high_.putSamples(highBuffer_.data(), frames);
    }

    std::size_t numSamples() const {
        return enabled_
            ? std::min(low_.numSamples(), high_.numSamples())
            : single_.numSamples();
    }

    std::size_t receiveSamples(float* interleaved, std::size_t frames) {
        if (!enabled_) return single_.receiveSamples(interleaved, frames);
        const std::size_t count = std::min(frames, numSamples());
        if (count == 0) return 0;
        lowBuffer_.resize(count * 2);
        highBuffer_.resize(count * 2);
        low_.receiveSamples(lowBuffer_.data(), count);
        high_.receiveSamples(highBuffer_.data(), count);
        for (std::size_t i = 0; i < count * 2; ++i) {
            interleaved[i] = lowBuffer_[i] + highBuffer_[i];
        }
        return count;
    }

    void flush() {
        single_.flush();
        low_.flush();
        high_.flush();
    }

private:
    struct BiquadState {
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        float x1b = 0, x2b = 0, y1b = 0, y2b = 0;
    };

    // Two cascaded Butterworth sections = Linkwitz-Riley 4th order.
    // LP and HP outputs sum flat (with matched phase) at 200 Hz.
    static float biquad(BiquadState& state, float input, bool lowPass) {
        constexpr double kSampleRate = 48000.0;
        constexpr double kCutoff = 200.0;
        constexpr double pi = 3.14159265358979323846;
        const double w = 2.0 * pi * kCutoff / kSampleRate;
        const double alpha = std::sin(w) / (2.0 * 0.7071067811865476);
        const double cosw = std::cos(w);
        double b0, b1, b2;
        if (lowPass) {
            b0 = (1.0 - cosw) / 2.0;
            b1 = 1.0 - cosw;
            b2 = b0;
        } else {
            b0 = (1.0 + cosw) / 2.0;
            b1 = -(1.0 + cosw);
            b2 = b0;
        }
        const double a0 = 1.0 + alpha;
        const double a1 = -2.0 * cosw;
        const double a2 = 1.0 - alpha;
        auto section = [&](float x, float& x1, float& x2, float& y1,
                           float& y2) {
            const float y = static_cast<float>(
                (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0);
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return y;
        };
        const float mid = section(input, state.x1, state.x2, state.y1,
                                  state.y2);
        return section(mid, state.x1b, state.x2b, state.y1b, state.y2b);
    }

    bool enabled_ = false;
    TimeStretcher single_;
    TimeStretcher low_;
    TimeStretcher high_;
    std::array<BiquadState, 2> lpState_{};
    std::array<BiquadState, 2> hpState_{};
    std::vector<float> lowBuffer_;
    std::vector<float> highBuffer_;
};

}  // namespace brickdjp
