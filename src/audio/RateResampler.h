#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace brickdjp {

// Band-limited varispeed interpolation: 64-tap Blackman windowed sinc
// with the cutoff scaled by 1/rate when pitching up, so high-frequency
// content cannot fold back as aliasing. Coefficients come from a
// precomputed kernel table, keeping the audio callback trig-free.
class RateResampler {
public:
    static constexpr int kTaps = 64;
    static constexpr int kFirstTap = -31;

    // Fills coefficients for sample positions kFirstTap..kFirstTap+kTaps-1
    // relative to the current frame, interpolating at `fraction`.
    static void coefficients(float fraction, float rate,
                             std::array<float, kTaps>& out) noexcept {
        const float cutoff = std::min(1.0f, 1.0f / std::max(rate, 0.01f)) * 0.94f;
        float sum = 0.0f;
        for (int i = 0; i < kTaps; ++i) {
            const float x = static_cast<float>(kFirstTap + i) - fraction;
            out[static_cast<std::size_t>(i)] = cutoff * sinc(cutoff * x) * window(x);
            sum += out[static_cast<std::size_t>(i)];
        }
        if (std::abs(sum) > 1e-9f) {
            for (float& value : out) value /= sum;
        }
    }

private:
    static float sinc(float u) noexcept {
        if (std::abs(u) >= 32.0f) return 0.0f;
        const auto& table = sincTable();
        const float position = (u + 32.0f) * 256.0f;
        const std::size_t index = static_cast<std::size_t>(position);
        const float fraction = position - static_cast<float>(index);
        const float a = table[std::min(index, table.size() - 1)];
        const float b = table[std::min(index + 1, table.size() - 1)];
        return a + (b - a) * fraction;
    }

    static float window(float x) noexcept {
        if (std::abs(x) >= 32.0f) return 0.0f;
        const auto& table = windowTable();
        const float position = (x + 32.0f) * 256.0f;
        const std::size_t index = static_cast<std::size_t>(position);
        const float fraction = position - static_cast<float>(index);
        const float a = table[std::min(index, table.size() - 1)];
        const float b = table[std::min(index + 1, table.size() - 1)];
        return a + (b - a) * fraction;
    }

    static const std::array<float, 16385>& sincTable() noexcept {
        static const std::array<float, 16385> table = [] {
            std::array<float, 16385> values{};
            constexpr double pi = 3.14159265358979323846;
            for (std::size_t i = 0; i < values.size(); ++i) {
                const double u = static_cast<double>(i) / 256.0 - 32.0;
                values[i] = static_cast<float>(
                    std::abs(u) < 1e-12 ? 1.0
                                         : std::sin(pi * u) / (pi * u));
            }
            return values;
        }();
        return table;
    }

    static const std::array<float, 16385>& windowTable() noexcept {
        static const std::array<float, 16385> table = [] {
            std::array<float, 16385> values{};
            constexpr double pi = 3.14159265358979323846;
            for (std::size_t i = 0; i < values.size(); ++i) {
                const double x = static_cast<double>(i) / 256.0 - 32.0;
                const double phase = (x + 32.0) / 64.0;
                values[i] = static_cast<float>(
                    0.42 - 0.5 * std::cos(2.0 * pi * phase) +
                    0.08 * std::cos(4.0 * pi * phase));
            }
            return values;
        }();
        return table;
    }
};

}  // namespace brickdjp
