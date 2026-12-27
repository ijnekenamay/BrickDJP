#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace brickdjp {

enum class TestSignalType : uint8_t { PinkNoise, WhiteNoise, Sweep, Sine };
enum class TestSignalChannel : uint8_t { Stereo, Left, Right, Mono };

struct TestSignalSettings {
    bool enabled = false;
    TestSignalType type = TestSignalType::PinkNoise;
    TestSignalChannel channel = TestSignalChannel::Stereo;
    float levelDb = -20.0f;
    float sineFrequency = 1000.0f;
    float sweepSeconds = 20.0f;
};

inline float testSignalMaxLevelDb(TestSignalType type) {
    return type == TestSignalType::PinkNoise ? -6.0f : -12.0f;
}

inline const char* testSignalTypeName(TestSignalType type) {
    switch (type) {
        case TestSignalType::PinkNoise: return "PINK NOISE";
        case TestSignalType::WhiteNoise: return "WHITE NOISE";
        case TestSignalType::Sweep: return "SINE SWEEP";
        case TestSignalType::Sine: return "SINE";
    }
    return "PINK NOISE";
}

inline const char* testSignalChannelName(TestSignalChannel channel) {
    switch (channel) {
        case TestSignalChannel::Stereo: return "STEREO";
        case TestSignalChannel::Left: return "LEFT";
        case TestSignalChannel::Right: return "RIGHT";
        case TestSignalChannel::Mono: return "MONO";
    }
    return "STEREO";
}

class TestSignalGenerator {
public:
    explicit TestSignalGenerator(float sampleRate = 48000.0f)
        : sampleRate_(sampleRate) {}

    void setSettings(TestSignalSettings settings) noexcept {
        settings.levelDb = std::clamp(
            settings.levelDb, -60.0f, testSignalMaxLevelDb(settings.type));
        settings.sineFrequency =
            std::clamp(settings.sineFrequency, 20.0f, 20000.0f);
        settings.sweepSeconds =
            std::clamp(settings.sweepSeconds, 5.0f, 60.0f);
        if (settings.enabled && !settings_.enabled) {
            elapsedFrames_ = 0;
            sweepPhase_ = 0.0;
            sweepPosition_ = 0.0;
        }
        if (settings.type != settings_.type) {
            sweepPhase_ = 0.0;
            sweepPosition_ = 0.0;
            sinePhase_ = 0.0;
        }
        settings_ = settings;
    }

    bool active() const noexcept {
        return settings_.enabled &&
               elapsedFrames_ < static_cast<uint64_t>(sampleRate_ * 60.0f);
    }
    float currentFrequency() const noexcept {
        return settings_.type == TestSignalType::Sweep
            ? sweepFrequency()
            : settings_.sineFrequency;
    }
    float remainingSeconds() const noexcept {
        if (!settings_.enabled) return 60.0f;
        const float elapsed = elapsedFrames_ / sampleRate_;
        return std::max(0.0f, 60.0f - elapsed);
    }

    // Replaces the buffer with the test signal (silence while fading out).
    void render(int16_t* samples, std::size_t frames) noexcept {
        if (!samples) return;
        constexpr float kFadeStep = 1.0f / 480.0f;  // 10 ms
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const bool shouldRun = active();
            envelope_ += std::clamp((shouldRun ? 1.0f : 0.0f) - envelope_,
                                    -kFadeStep, kFadeStep);
            float left = 0.0f;
            float right = 0.0f;
            if (envelope_ > 0.0f) {
                generate(left, right);
                const float gain = std::pow(10.0f, settings_.levelDb / 20.0f) *
                                   envelope_;
                left *= gain;
                right *= gain;
                if (shouldRun) ++elapsedFrames_;
            }
            samples[frame * 2] = toSample(left);
            samples[frame * 2 + 1] = toSample(right);
        }
        if (!active()) settings_.enabled = false;
    }

private:
    struct PinkState {
        float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    };

    static int16_t toSample(float value) noexcept {
        return static_cast<int16_t>(std::clamp(
            std::round(value * 32767.0f), -32768.0f, 32767.0f));
    }
    float white(uint32_t& state) noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (state / 2147483648.0f) - 1.0f;
    }
    float pink(uint32_t& rng, PinkState& s) noexcept {
        const float w = white(rng);
        s.b0 = 0.99886f * s.b0 + w * 0.0555179f;
        s.b1 = 0.99332f * s.b1 + w * 0.0750759f;
        s.b2 = 0.96900f * s.b2 + w * 0.1538520f;
        s.b3 = 0.86650f * s.b3 + w * 0.3104856f;
        s.b4 = 0.55000f * s.b4 + w * 0.5329522f;
        s.b5 = -0.7616f * s.b5 - w * 0.0168980f;
        const float output = s.b0 + s.b1 + s.b2 + s.b3 + s.b4 + s.b5 +
                             s.b6 + w * 0.5362f;
        s.b6 = w * 0.115926f;
        // Paul Kellet filter. Scale keeps peaks bounded at the -6 dBFS cap;
        // RMS therefore sits several dB below the displayed level.
        return output * 0.25f;
    }
    float sweepFrequency() const noexcept {
        const double ratio = std::clamp(
            sweepPosition_ / (settings_.sweepSeconds * sampleRate_), 0.0, 1.0);
        return static_cast<float>(20.0 * std::pow(1000.0, ratio));
    }
    void generate(float& left, float& right) noexcept {
        constexpr double kTwoPi = 6.28318530717958647692;
        switch (settings_.type) {
            case TestSignalType::PinkNoise:
                left = pink(rngLeft_, pinkLeft_);
                right = pink(rngRight_, pinkRight_);
                break;
            case TestSignalType::WhiteNoise:
                // Uniform noise scaled to the requested RMS level.
                left = white(rngLeft_) * 1.7320508f;
                right = white(rngRight_) * 1.7320508f;
                break;
            case TestSignalType::Sweep: {
                const float frequency = sweepFrequency();
                sweepPhase_ += kTwoPi * frequency / sampleRate_;
                if (sweepPhase_ >= kTwoPi) sweepPhase_ -= kTwoPi;
                left = right = static_cast<float>(std::sin(sweepPhase_));
                sweepPosition_ += 1.0;
                if (sweepPosition_ >= settings_.sweepSeconds * sampleRate_) {
                    sweepPosition_ = 0.0;
                    sweepPhase_ = 0.0;
                }
                break;
            }
            case TestSignalType::Sine:
                sinePhase_ += kTwoPi * settings_.sineFrequency / sampleRate_;
                if (sinePhase_ >= kTwoPi) sinePhase_ -= kTwoPi;
                left = right = static_cast<float>(std::sin(sinePhase_));
                break;
        }
        switch (settings_.channel) {
            case TestSignalChannel::Stereo: break;
            case TestSignalChannel::Left: right = 0.0f; break;
            case TestSignalChannel::Right: left = 0.0f; break;
            case TestSignalChannel::Mono: {
                const float mono = (left + right) * 0.5f;
                left = right = mono;
                break;
            }
        }
    }

    float sampleRate_;
    TestSignalSettings settings_{};
    uint64_t elapsedFrames_ = 0;
    float envelope_ = 0.0f;
    uint32_t rngLeft_ = 0x12345678U;
    uint32_t rngRight_ = 0x9ABCDEF1U;
    PinkState pinkLeft_{};
    PinkState pinkRight_{};
    double sinePhase_ = 0.0;
    double sweepPhase_ = 0.0;
    double sweepPosition_ = 0.0;
};

} // namespace brickdjp
