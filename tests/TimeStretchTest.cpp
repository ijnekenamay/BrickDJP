#include "audio/TimeStretch.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
bool check(bool condition, const char* message) {
    if (!condition) std::fprintf(stderr, "FAIL: %s\n", message);
    return condition;
}

std::vector<float> stretch(double tempo, std::size_t frames) {
    brickdjp::TimeStretcher stretcher;
    stretcher.setTempo(tempo);
    std::vector<float> input(frames * 2);
    for (std::size_t i = 0; i < frames; ++i) {
        const float value = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f *
                                            static_cast<float>(i) / 48000.0f);
        input[i * 2] = value;
        input[i * 2 + 1] = value;
    }
    std::vector<float> output;
    std::vector<float> buffer(8192 * 2);
    for (std::size_t pos = 0; pos < frames; pos += 1024) {
        const std::size_t chunk = std::min<std::size_t>(1024, frames - pos);
        stretcher.putSamples(input.data() + pos * 2, chunk);
        std::size_t received = 0;
        while ((received = stretcher.receiveSamples(buffer.data(), 8192)) > 0) {
            output.insert(output.end(), buffer.begin(),
                          buffer.begin() + static_cast<std::ptrdiff_t>(received * 2));
        }
    }
    stretcher.flush();
    std::size_t received = 0;
    while ((received = stretcher.receiveSamples(buffer.data(), 8192)) > 0) {
        output.insert(output.end(), buffer.begin(),
                      buffer.begin() + static_cast<std::ptrdiff_t>(received * 2));
    }
    return output;
}
}  // namespace

int main() {
    bool ok = true;
    for (double tempo : {0.84, 0.92, 1.0, 1.08, 1.16}) {
        const std::size_t frames = 48000 * 2;
        const auto output = stretch(tempo, frames);
        const double expected = static_cast<double>(frames) / tempo;
        const double actual = static_cast<double>(output.size() / 2);
        ok &= check(std::abs(actual - expected) < 64.0,
                    "output length matches tempo");
        double peak = 0.0;
        double sum = 0.0;
        for (float value : output) {
            peak = std::max(peak, static_cast<double>(std::abs(value)));
            sum += static_cast<double>(value) * value;
        }
        const double rms = std::sqrt(sum / static_cast<double>(output.size()));
        ok &= check(peak > 0.3 && peak < 0.75, "sine level preserved");
        ok &= check(rms > 0.25 && rms < 0.45, "sine RMS preserved");
        std::fprintf(stderr, "tempo=%.2f frames=%.0f expected=%.0f peak=%.3f rms=%.3f\n",
                     tempo, actual, expected, peak, rms);
    }
    // Alignment: a level step at frame 72000 must cross zero at
    // 72000/tempo in the output, not a latency later.
    {
        brickdjp::TimeStretcher stretcher;
        stretcher.setTempo(1.05);
        std::vector<float> input(192000 * 2);
        for (std::size_t i = 0; i < 192000; ++i) {
            const float value = i < 72000 ? -0.366f : 0.366f;
            input[i * 2] = value;
            input[i * 2 + 1] = value;
        }
        std::vector<float> output;
        std::vector<float> buffer(8192 * 2);
        for (std::size_t pos = 0; pos < 192000; pos += 1024) {
            const std::size_t chunk = std::min<std::size_t>(1024, 192000 - pos);
            stretcher.putSamples(input.data() + pos * 2, chunk);
            std::size_t received = 0;
            while ((received = stretcher.receiveSamples(buffer.data(), 8192)) > 0) {
                output.insert(output.end(), buffer.begin(),
                              buffer.begin() + static_cast<std::ptrdiff_t>(received * 2));
            }
        }
        stretcher.flush();
        std::size_t received = 0;
        while ((received = stretcher.receiveSamples(buffer.data(), 8192)) > 0) {
            output.insert(output.end(), buffer.begin(),
                          buffer.begin() + static_cast<std::ptrdiff_t>(received * 2));
        }
        std::size_t cross = output.size() / 2;
        for (std::size_t i = 60000; i < output.size() / 2; ++i) {
            if (output[i * 2] > 0.0f) { cross = i; break; }
        }
        std::fprintf(stderr, "step cross=%zu expected=%.0f\n", cross, 72000 / 1.05);
        ok &= check(std::abs(static_cast<double>(cross) - 72000 / 1.05) < 256.0,
                    "step alignment within 256 frames");
    }
    // Short input below the priming latency must still flush cleanly.
    const auto shortOutput = stretch(0.92, 1000);
    ok &= check(!shortOutput.empty(), "short input produces output");
    return ok ? 0 : 1;
}
