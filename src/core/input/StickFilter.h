#pragma once

namespace djplayer::input {

enum class StickCurve {
    Linear,
    Square,
};

// Deadzone, curve and neutral calibration for one analog axis (INP-002,
// JOG-006). The filter is allocation-free and can be used from the input
// thread. Calibration keeps the full positive/negative range after shifting
// the neutral point.
struct StickConfig {
    float deadzone{0.10F};
    StickCurve curve{StickCurve::Linear};
    float center{0.0F};
};

class StickFilter {
public:
    void setConfig(const StickConfig& config) noexcept;
    [[nodiscard]] const StickConfig& config() const noexcept {
        return config_;
    }

    void setCenter(float center) noexcept;
    void calibrate(float raw_center) noexcept;

    [[nodiscard]] float process(float raw) const noexcept;

private:
    StickConfig config_{};
};

}  // namespace djplayer::input
