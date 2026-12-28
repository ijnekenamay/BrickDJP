#include "audio/RateResampler.h"
#include "audio/SrcStream.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
double errorDb(double frequency, float rate) {
    constexpr double sampleRate = 48000.0;
    constexpr int frames = 96000;
    std::vector<double> source(frames * 2 + 128);
    for (std::size_t i = 0; i < source.size(); ++i) {
        source[i] = std::sin(2.0 * 3.141592653589793 * frequency *
                             static_cast<double>(i) / sampleRate);
    }
    double error = 0.0;
    double reference = 0.0;
    for (int frame = 0; frame < frames; ++frame) {
        const double position = 64.0 + frame * static_cast<double>(rate);
        const auto offset = static_cast<std::size_t>(position);
        const float fraction = static_cast<float>(position - offset);
        std::array<float, brickdjp::RateResampler::kTaps> coeff{};
        brickdjp::RateResampler::coefficients(fraction, rate, coeff);
        double value = 0.0;
        for (int tap = 0; tap < brickdjp::RateResampler::kTaps; ++tap) {
            const auto index = static_cast<std::size_t>(
                static_cast<int>(offset) +
                brickdjp::RateResampler::kFirstTap + tap);
            value += coeff[static_cast<std::size_t>(tap)] * source[index];
        }
        const double ideal = frequency * rate < sampleRate / 2.0
            ? std::sin(2.0 * 3.141592653589793 * frequency * position / sampleRate)
            : 0.0;
        error += (value - ideal) * (value - ideal);
        reference += ideal * ideal;
    }
    const double denominator = reference > 0.0 ? reference : frames / 2.0;
    return 10.0 * std::log10(error / denominator);
}
}  // namespace

int main() {
    bool ok = true;
    for (float rate : {0.84f, 1.16f}) {
        for (double frequency : {1000.0, 5000.0, 10000.0, 15000.0}) {
            const double error = errorDb(frequency, rate);
            std::fprintf(stderr, "rate=%.2f freq=%.0f error=%.1f dB\n",
                         static_cast<double>(rate), frequency, error);
            if (error > -55.0) ok = false;
        }
    }
    // Above the scaled Nyquist limit the tone must be filtered, not folded.
    const double alias = errorDb(22000.0, 1.16f);
    std::fprintf(stderr, "alias check error=%.1f dB\n", alias);
    if (alias > -40.0) ok = false;

    // Phase 1 SRC: 44.1 kHz sine to 48 kHz, error vs ideal.
    for (double frequency : {1000.0, 10000.0, 18000.0}) {
        brickdjp::SrcStream src;
        src.reset(44100, 2);
        std::vector<int16_t> input(44100 * 2);
        for (int i = 0; i < 44100; ++i) {
            const auto v = static_cast<int16_t>(std::round(
                30000.0 * std::sin(2.0 * 3.141592653589793 * frequency * i / 44100.0)));
            input[i * 2] = v;
            input[i * 2 + 1] = v;
        }
        src.put(input.data(), 44100);
        src.flush();
        std::vector<float> out(48000 * 2);
        const std::size_t got = src.get(out.data(), 48000);
        double error = 0.0, reference = 0.0;
        for (std::size_t i = 1000; i + 1000 < got; ++i) {
            const double ideal = 30000.0 / 32768.0 *
                std::sin(2.0 * 3.141592653589793 * frequency *
                         static_cast<double>(i) / 48000.0);
            const double diff = out[i * 2] - ideal;
            error += diff * diff;
            reference += ideal * ideal;
        }
        const double db = 10.0 * std::log10(error / reference);
        std::fprintf(stderr, "src 44.1k freq=%.0f frames=%zu error=%.1f dB\n",
                     frequency, got, db);
        if (got < 47900 || db > -60.0) ok = false;
    }
    // 48 kHz passthrough is exact.
    {
        brickdjp::SrcStream src;
        src.reset(48000, 2);
        std::vector<int16_t> input = {1000, -2000, 3000, -4000, 32767, -32768};
        src.put(input.data(), 3);
        src.flush();
        std::array<float, 6> out{};
        if (src.get(out.data(), 3) != 3) ok = false;
        for (std::size_t i = 0; i < 6; ++i) {
            if (out[i] != input[i] / 32768.0f) ok = false;
        }
    }
    return ok ? 0 : 1;
}
