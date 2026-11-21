#include "core/input/StickFilter.h"

#include <algorithm>
#include <cmath>

namespace djplayer::input {
namespace {

float clampUnit(float value) noexcept {
    return std::clamp(value, -1.0F, 1.0F);
}

}  // namespace

void StickFilter::setConfig(const StickConfig& config) noexcept {
    config_ = config;
    config_.deadzone = std::clamp(config_.deadzone, 0.0F, 0.95F);
    config_.center = clampUnit(config_.center);
}

void StickFilter::setCenter(float center) noexcept {
    config_.center = clampUnit(center);
}

void StickFilter::calibrate(float raw_center) noexcept {
    setCenter(raw_center);
}

float StickFilter::process(float raw) const noexcept {
    float value = clampUnit(raw) - config_.center;
    if (value > 0.0F) {
        const float positive_range = 1.0F - config_.center;
        if (positive_range > 0.0F) {
            value /= positive_range;
        }
    } else if (value < 0.0F) {
        const float negative_range = 1.0F + config_.center;
        if (negative_range > 0.0F) {
            value /= negative_range;
        }
    }
    value = clampUnit(value);

    const float magnitude = std::fabs(value);
    if (magnitude <= config_.deadzone) {
        return 0.0F;
    }

    const float normalized =
        (magnitude - config_.deadzone) / (1.0F - config_.deadzone);
    const float shaped = config_.curve == StickCurve::Square
                             ? normalized * normalized
                             : normalized;
    return std::copysign(shaped, value);
}

}  // namespace djplayer::input
