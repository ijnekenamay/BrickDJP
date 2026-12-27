#include "audio/ParametricEq.h"
#include "audio/TestSignal.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace brickdjp;
namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

double sineRmsDb(ParametricEqProcessor& eq, double frequency) {
    std::vector<int16_t> samples(48000 * 2);
    for (int i = 0; i < 48000; ++i) {
        const double value = 0.1 * std::sin(2.0 * M_PI * frequency * i / 48000.0);
        samples[i * 2] = samples[i * 2 + 1] =
            static_cast<int16_t>(value * 32767.0);
    }
    eq.process(samples.data(), 48000);
    double sum = 0.0;
    for (int i = 24000; i < 48000; ++i) {
        const double value = samples[i * 2] / 32768.0;
        sum += value * value;
    }
    return 20.0 * std::log10(std::sqrt(sum / 24000.0) / (0.1 / std::sqrt(2.0)));
}
} // namespace

int main() {
    EqSettings settings;
    ParametricEqProcessor flat;
    std::vector<int16_t> identity{1000, -2000, 20000, -20000};
    const auto before = identity;
    flat.process(identity.data(), 2);
    check(std::abs(identity[0] - before[0]) <= 1 &&
          std::abs(identity[2] - before[2]) <= 2, "flat is transparent");

    settings.preset = EqPreset::User;
    settings.userBands[2].gainDb = 6.0f;
    ParametricEqProcessor boosted;
    boosted.setSettings(settings, true);
    check(std::abs(sineRmsDb(boosted, 1000.0) - 6.0) < 0.35,
          "peaking band boosts center");
    ParametricEqProcessor boostedLow;
    boostedLow.setSettings(settings, true);
    check(std::abs(sineRmsDb(boostedLow, 100.0)) < 0.6,
          "peaking band leaves far frequency");

    settings = {};
    settings.preset = EqPreset::Donshari;
    const EqActiveSettings donshari = activeEqSettings(settings);
    check(eqResponseDb(donshari, 50.0f, 48000.0f) > -2.0f,
          "donshari low response with headroom");
    check(eqResponseDb(donshari, 1000.0f, 48000.0f) < -4.0f,
          "donshari mid cut");
    check(ParametricEqProcessor::softLimit(0.5f) == 0.5f,
          "limiter identity below threshold");
    check(ParametricEqProcessor::softLimit(4.0f) < 1.0f &&
          ParametricEqProcessor::softLimit(4.0f) > 0.99f,
          "limiter bounds peaks");

    TestSignalGenerator generator;
    TestSignalSettings test;
    test.enabled = true;
    test.type = TestSignalType::PinkNoise;
    test.levelDb = -20.0f;
    generator.setSettings(test);
    std::vector<int16_t> noise(48000 * 2);
    generator.render(noise.data(), 48000);
    double sum = 0.0;
    int peak = 0;
    for (int i = 4800; i < 48000; ++i) {
        const double value = noise[i * 2] / 32768.0;
        sum += value * value;
        peak = std::max(peak, std::abs(static_cast<int>(noise[i * 2])));
    }
    const double rmsDb = 20.0 * std::log10(std::sqrt(sum / 43200.0));
    check(rmsDb > -30.0 && rmsDb < -24.0, "pink noise level");
    check(peak < 32767, "pink noise peak bounded");
    check(generator.active(), "test signal active before auto stop");
    std::vector<int16_t> rest(48000 * 2);
    for (int second = 0; second < 61; ++second)
        generator.render(rest.data(), 48000);
    check(!generator.active(), "test signal auto stops");

    test.type = TestSignalType::WhiteNoise;
    test.levelDb = 0.0f;  // must clamp to -12 dBFS
    generator.setSettings(test);
    generator.render(noise.data(), 48000);
    sum = 0.0;
    for (int i = 4800; i < 48000; ++i) {
        const double value = noise[i * 2] / 32768.0;
        sum += value * value;
    }
    check(20.0 * std::log10(std::sqrt(sum / 43200.0)) < -10.0,
          "white noise level cap");

    test.type = TestSignalType::Sine;
    test.levelDb = -20.0f;
    test.channel = TestSignalChannel::Left;
    generator.setSettings(test);
    generator.render(noise.data(), 4800);
    bool rightSilent = true;
    for (int i = 0; i < 4800; ++i) rightSilent &= noise[i * 2 + 1] == 0;
    check(rightSilent, "left-only channel");

    return failures ? 1 : 0;
}
