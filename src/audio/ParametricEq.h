#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace brickdjp {

enum class EqBandType : uint8_t { LowShelf, Peaking, HighShelf };
enum class EqPreset : uint8_t { Flat, ClubMild, Donshari, User };

struct EqBand {
    EqBandType type = EqBandType::Peaking;
    float frequency = 1000.0f;
    float gainDb = 0.0f;
    float q = 1.0f;
};

struct EqSettings {
    EqPreset preset = EqPreset::Flat;
    bool bypass = false;
    std::array<EqBand, 5> userBands{{
        {EqBandType::LowShelf, 80.0f, 0.0f, 0.7f},
        {EqBandType::Peaking, 250.0f, 0.0f, 1.0f},
        {EqBandType::Peaking, 1000.0f, 0.0f, 1.0f},
        {EqBandType::Peaking, 4000.0f, 0.0f, 1.0f},
        {EqBandType::HighShelf, 10000.0f, 0.0f, 0.7f},
    }};
    float userOverallGainDb = 0.0f;
};

struct EqActiveSettings {
    std::array<EqBand, 5> bands{};
    float overallGainDb = 0.0f;
    bool bypass = false;
};

inline EqActiveSettings activeEqSettings(const EqSettings& settings) {
    EqActiveSettings active;
    active.bypass = settings.bypass;
    active.bands = settings.userBands;
    active.overallGainDb = settings.userOverallGainDb;
    switch (settings.preset) {
        case EqPreset::Flat:
            active.bands = EqSettings{}.userBands;
            active.overallGainDb = 0.0f;
            break;
        case EqPreset::ClubMild:
            active.bands = {{
                {EqBandType::LowShelf, 70.0f, 2.5f, 0.7f},
                {EqBandType::Peaking, 250.0f, -1.0f, 1.0f},
                {EqBandType::Peaking, 1000.0f, -0.5f, 1.0f},
                {EqBandType::Peaking, 4000.0f, 0.0f, 1.0f},
                {EqBandType::HighShelf, 12000.0f, 1.0f, 0.7f},
            }};
            active.overallGainDb = -3.0f;
            break;
        case EqPreset::Donshari:
            active.bands = {{
                {EqBandType::LowShelf, 70.0f, 3.5f, 0.7f},
                {EqBandType::Peaking, 300.0f, -2.0f, 1.0f},
                {EqBandType::Peaking, 1000.0f, -1.5f, 1.0f},
                {EqBandType::Peaking, 8000.0f, 1.0f, 1.0f},
                {EqBandType::HighShelf, 14000.0f, 1.5f, 0.7f},
            }};
            active.overallGainDb = -4.0f;
            break;
        case EqPreset::User:
            break;
    }
    return active;
}

inline const char* eqPresetName(EqPreset preset) {
    switch (preset) {
        case EqPreset::Flat: return "FLAT";
        case EqPreset::ClubMild: return "CLUB MILD";
        case EqPreset::Donshari: return "DONSHARI";
        case EqPreset::User: return "USER";
    }
    return "FLAT";
}

inline void clampEqBand(std::size_t index, EqBand& band) {
    static constexpr std::array<std::array<float, 2>, 5> ranges{{
        {{20.0f, 400.0f}}, {{60.0f, 1000.0f}}, {{200.0f, 4000.0f}},
        {{800.0f, 12000.0f}}, {{3000.0f, 16000.0f}},
    }};
    const auto range = ranges[std::min<std::size_t>(index, 4)];
    if (!std::isfinite(band.frequency)) band.frequency = 1000.0f;
    if (!std::isfinite(band.gainDb)) band.gainDb = 0.0f;
    if (!std::isfinite(band.q)) band.q = 1.0f;
    band.frequency = std::clamp(band.frequency, range[0], range[1]);
    band.gainDb = std::clamp(band.gainDb, -12.0f, 12.0f);
    band.q = std::clamp(band.q, 0.4f, 8.0f);
}

inline void sanitizeEqSettings(EqSettings& settings) {
    if (static_cast<uint8_t>(settings.preset) > 3)
        settings.preset = EqPreset::Flat;
    static constexpr std::array<EqBandType, 5> types{
        EqBandType::LowShelf, EqBandType::Peaking, EqBandType::Peaking,
        EqBandType::Peaking, EqBandType::HighShelf};
    for (std::size_t i = 0; i < settings.userBands.size(); ++i) {
        settings.userBands[i].type = types[i];
        clampEqBand(i, settings.userBands[i]);
    }
    if (!std::isfinite(settings.userOverallGainDb))
        settings.userOverallGainDb = 0.0f;
    settings.userOverallGainDb =
        std::clamp(settings.userOverallGainDb, -12.0f, 0.0f);
}

struct BiquadCoefficients {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
};

inline BiquadCoefficients makeEqCoefficients(const EqBand& band,
                                             float sampleRate) {
    constexpr float kPi = 3.14159265358979323846f;
    const float frequency = std::clamp(band.frequency, 10.0f,
                                       sampleRate * 0.49f);
    const float gain = std::clamp(band.gainDb, -12.0f, 12.0f);
    const float q = std::clamp(band.q, 0.4f, 8.0f);
    if (std::abs(gain) < 0.0001f) return {};
    const float a = std::pow(10.0f, gain / 40.0f);
    const float w0 = 2.0f * kPi * frequency / sampleRate;
    const float cosW = std::cos(w0);
    const float sinW = std::sin(w0);
    const float alpha = sinW / (2.0f * q);
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a0 = 1.0f, a1 = 0.0f, a2 = 0.0f;
    if (band.type == EqBandType::Peaking) {
        b0 = 1.0f + alpha * a;
        b1 = -2.0f * cosW;
        b2 = 1.0f - alpha * a;
        a0 = 1.0f + alpha / a;
        a1 = -2.0f * cosW;
        a2 = 1.0f - alpha / a;
    } else if (band.type == EqBandType::LowShelf) {
        const float sqrtA = std::sqrt(a);
        b0 = a * ((a + 1.0f) - (a - 1.0f) * cosW + 2.0f * sqrtA * alpha);
        b1 = 2.0f * a * ((a - 1.0f) - (a + 1.0f) * cosW);
        b2 = a * ((a + 1.0f) - (a - 1.0f) * cosW - 2.0f * sqrtA * alpha);
        a0 = (a + 1.0f) + (a - 1.0f) * cosW + 2.0f * sqrtA * alpha;
        a1 = -2.0f * ((a - 1.0f) + (a + 1.0f) * cosW);
        a2 = (a + 1.0f) + (a - 1.0f) * cosW - 2.0f * sqrtA * alpha;
    } else {
        const float sqrtA = std::sqrt(a);
        b0 = a * ((a + 1.0f) + (a - 1.0f) * cosW + 2.0f * sqrtA * alpha);
        b1 = -2.0f * a * ((a - 1.0f) + (a + 1.0f) * cosW);
        b2 = a * ((a + 1.0f) + (a - 1.0f) * cosW - 2.0f * sqrtA * alpha);
        a0 = (a + 1.0f) - (a - 1.0f) * cosW + 2.0f * sqrtA * alpha;
        a1 = 2.0f * ((a - 1.0f) - (a + 1.0f) * cosW);
        a2 = (a + 1.0f) - (a - 1.0f) * cosW - 2.0f * sqrtA * alpha;
    }
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

inline float eqResponseDb(const EqActiveSettings& settings, float frequency,
                          float sampleRate) {
    if (settings.bypass) return 0.0f;
    constexpr float kPi = 3.14159265358979323846f;
    const float w = 2.0f * kPi * std::clamp(frequency, 1.0f,
                                             sampleRate * 0.499f) /
                    sampleRate;
    const float cw = std::cos(w), sw = std::sin(w);
    const float c2w = std::cos(2.0f * w), s2w = std::sin(2.0f * w);
    double magnitude = std::pow(10.0, settings.overallGainDb / 20.0);
    for (const EqBand& band : settings.bands) {
        const BiquadCoefficients c = makeEqCoefficients(band, sampleRate);
        const double nr = c.b0 + c.b1 * cw + c.b2 * c2w;
        const double ni = -(c.b1 * sw + c.b2 * s2w);
        const double dr = 1.0 + c.a1 * cw + c.a2 * c2w;
        const double di = -(c.a1 * sw + c.a2 * s2w);
        magnitude *= std::sqrt((nr * nr + ni * ni) /
                               std::max(1e-20, dr * dr + di * di));
    }
    return static_cast<float>(20.0 * std::log10(std::max(1e-9, magnitude)));
}

class ParametricEqProcessor {
public:
    explicit ParametricEqProcessor(float sampleRate = 48000.0f)
        : sampleRate_(sampleRate) {
        setSettings(EqSettings{}, true);
    }

    void setSettings(const EqSettings& settings, bool immediate = false) {
        target_ = activeEqSettings(settings);
        for (std::size_t i = 0; i < bands_.size(); ++i) {
            bands_[i].target = target_.bypass
                ? BiquadCoefficients{}
                : makeEqCoefficients(target_.bands[i], sampleRate_);
            if (immediate) bands_[i].current = bands_[i].target;
        }
        targetGain_ = target_.bypass
            ? 1.0f
            : std::pow(10.0f, target_.overallGainDb / 20.0f);
        if (immediate) currentGain_ = targetGain_;
    }

    // Processes interleaved stereo int16 in place. No allocation or locking.
    void process(int16_t* samples, std::size_t frames) noexcept {
        processImpl(samples, samples, frames, 32767.0f);
    }
    // 24-bit output path: int16 in, int32 out at full 32-bit scale
    // (SDL S32 expects full-range values; 24-bit magnitude would be
    // 48 dB too quiet). TPDF dither matched to 24-bit quantization.
    void processTo32(const int16_t* input, int32_t* output,
                     std::size_t frames) noexcept {
        processImpl(input, output, frames, 2147483392.0f, 8388607.0f);
    }

private:
    template <typename Out>
    void processImpl(const int16_t* samples, Out* output,
                     std::size_t frames, float outScale,
                     float ditherScale = 0.0f) noexcept {
        if (ditherScale == 0.0f) ditherScale = outScale;
        if (!samples || !output) return;
        float blockPeak = 0.0f;
        float blockReduction = 0.0f;
        constexpr float kSmooth = 0.00104f;  // about 20 ms at 48 kHz
        for (std::size_t frame = 0; frame < frames; ++frame) {
            for (auto& band : bands_) {
                auto& c = band.current;
                const auto& t = band.target;
                c.b0 += (t.b0 - c.b0) * kSmooth;
                c.b1 += (t.b1 - c.b1) * kSmooth;
                c.b2 += (t.b2 - c.b2) * kSmooth;
                c.a1 += (t.a1 - c.a1) * kSmooth;
                c.a2 += (t.a2 - c.a2) * kSmooth;
            }
            currentGain_ += (targetGain_ - currentGain_) * kSmooth;
            for (int channel = 0; channel < 2; ++channel) {
                float value = samples[frame * 2 + channel] / 32768.0f;
                for (auto& band : bands_) {
                    auto& state = band.state[channel];
                    const float output = band.current.b0 * value +
                        band.current.b1 * state.x1 +
                        band.current.b2 * state.x2 -
                        band.current.a1 * state.y1 -
                        band.current.a2 * state.y2;
                    state.x2 = state.x1;
                    state.x1 = value;
                    state.y2 = state.y1;
                    state.y1 = flushDenormal(output);
                    value = state.y1;
                }
                value *= currentGain_;
                // True-peak detection: 4x Catmull-Rom inter-sample estimate
                // between the previous and current sample, stereo-linked
                // gain reduction toward the -1 dBTP ceiling.
                float tp = std::abs(value);
                {
                    const float p0 = tpHistory_[channel][0];
                    const float p1 = tpHistory_[channel][1];
                    for (float t : {0.25f, 0.5f, 0.75f}) {
                        const float interp = 0.5f *
                            ((2.0f * p1) + (-p0 + value) * t +
                             (2.0f * p0 - 5.0f * p1 + 4.0f * value) * t * t +
                             (-p0 + 3.0f * p1 - 3.0f * value) * t * t * t);
                        tp = std::max(tp, std::abs(interp));
                    }
                    tpHistory_[channel][0] = p1;
                    tpHistory_[channel][1] = value;
                }
                constexpr float kCeiling = 0.89125094f;  // -1 dBTP
                const float targetGain =
                    tp > kCeiling ? kCeiling / tp : 1.0f;
                if (targetGain < tpGain_)
                    tpGain_ = targetGain;  // instant attack
                else
                    tpGain_ += (targetGain - tpGain_) * 0.0005f;  // release
                const float limited = softLimit(value * tpGain_);
                blockReduction = std::max(
                    blockReduction,
                    std::abs(value) > 1e-9f
                        ? 20.0f * std::log10(std::abs(value) /
                                             std::max(1e-9f, std::abs(limited)))
                        : 0.0f);
                blockPeak = std::max(blockPeak, std::abs(limited));
                // TPDF dither at the final 16-bit quantization; exact
                // silence stays silent so DAC auto-mute behaviour and
                // the keep-alive noise floor remain predictable.
                float dither = 0.0f;
                if (limited != 0.0f) {
                    dither = (nextRandom() + nextRandom() - 1.0f) / ditherScale;
                }
                output[frame * 2 + channel] = static_cast<Out>(
                    std::clamp(std::round((limited + dither) * outScale),
                               -outScale - 1.0f, outScale));
            }
        }
        peak_ = std::max(blockPeak, peak_ * 0.92f);
        limiterReductionDb_ =
            std::max(blockReduction, limiterReductionDb_ * 0.92f);
    }

public:
    float peak() const noexcept { return peak_; }
    float limiterReductionDb() const noexcept {
        return limiterReductionDb_;
    }

    static float softLimit(float value) noexcept {
        constexpr float threshold = 0.89125094f;  // -1 dBFS
        const float magnitude = std::abs(value);
        if (magnitude <= threshold) return value;
        const float excess = (magnitude - threshold) / (1.0f - threshold);
        const float limited = threshold +
            (1.0f - threshold) * std::tanh(excess);
        return std::copysign(std::min(limited, 0.999969f), value);
    }

private:
    struct State { float x1 = 0, x2 = 0, y1 = 0, y2 = 0; };
    struct BandState {
        BiquadCoefficients current;
        BiquadCoefficients target;
        std::array<State, 2> state{};
    };
    static float flushDenormal(float value) noexcept {
        return std::abs(value) < 1e-18f ? 0.0f : value;
    }

    float sampleRate_;
    EqActiveSettings target_{};
    std::array<BandState, 5> bands_{};
    float currentGain_ = 1.0f;
    float targetGain_ = 1.0f;
    float nextRandom() noexcept {
        ditherState_ ^= ditherState_ << 13;
        ditherState_ ^= ditherState_ >> 17;
        ditherState_ ^= ditherState_ << 5;
        return static_cast<float>(ditherState_ >> 8) / 16777216.0f;
    }

    uint32_t ditherState_ = 0x2545f491U;
    float tpHistory_[2][2] = {};
    float tpGain_ = 1.0f;
    float peak_ = 0.0f;
    float limiterReductionDb_ = 0.0f;
};

} // namespace brickdjp
