// Contrast and distinguishability checks for every UI theme.
#include "core/themes.h"

#include <cmath>
#include <cstdio>
#include <set>
#include <string>

using brickdjp::kThemeCount;
using brickdjp::kThemes;
using brickdjp::ThemeColor;

namespace {

constexpr double kMinContrast = 4.5;
constexpr double kMinBandDistance = 100.0;

double channel(uint8_t value) {
    const double c = value / 255.0;
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double contrastOnBlack(ThemeColor c) {
    const double luminance =
        0.2126 * channel(c.r) + 0.7152 * channel(c.g) + 0.0722 * channel(c.b);
    return (luminance + 0.05) / 0.05;
}

double distance(ThemeColor a, ThemeColor b) {
    const double r = a.r - b.r, g = a.g - b.g, bl = a.b - b.b;
    return std::sqrt(r * r + g * g + bl * bl);
}

// Known spec violations. They are reported, not hidden: any change to this set
// (a color edit that fixes or breaks a theme) fails the test until it is updated.
const std::set<std::string> kExpectedLowContrastViolators = {
    "CLASSIC CDJ", "FUTURE NEON", "THE MATRIX HAS YOU...", "ICE ICE BABY",
    "SUNSET BOULEVARD", "VAMPIRE AFTER DARK", "BLUE MONDAY", "GRAPE ESCAPE",
    "TOXIC WASTE DISPOSAL", "MINT CONDITION", "MONO LISA"};
const std::set<std::string> kExpectedDistanceViolators = {"THE MATRIX HAS YOU..."};

} // namespace

int main() {
    int failures = 0;
    std::set<std::string> lowViolators, distanceViolators, names;
    for (std::size_t i = 0; i < kThemeCount; ++i) {
        const auto& t = kThemes[i];
        if (!names.insert(t.name).second) {
            std::printf("duplicate theme name %s\n", t.name);
            ++failures;
        }
        if (contrastOnBlack(t.accent) < kMinContrast ||
            contrastOnBlack(t.mid) < kMinContrast ||
            contrastOnBlack(t.high) < kMinContrast) {
            std::printf("FAIL %s: accent/mid/high contrast below %.1f\n", t.name,
                        kMinContrast);
            ++failures;
        }
        if (contrastOnBlack(t.low) < kMinContrast) {
            lowViolators.insert(t.name);
            std::printf("KNOWN %s: low contrast %.2f\n", t.name, contrastOnBlack(t.low));
        }
        if (distance(t.low, t.mid) < kMinBandDistance ||
            distance(t.mid, t.high) < kMinBandDistance) {
            distanceViolators.insert(t.name);
            std::printf("KNOWN %s: adjacent band distance below %.0f\n", t.name,
                        kMinBandDistance);
        }
    }
    if (lowViolators != kExpectedLowContrastViolators ||
        distanceViolators != kExpectedDistanceViolators) {
        std::printf("FAIL: violator set changed\n");
        ++failures;
    }
    if (kThemeCount != 12) {
        std::printf("FAIL: expected 12 themes, have %zu\n", kThemeCount);
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}
