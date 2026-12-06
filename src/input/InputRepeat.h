#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace brickdjp {

// ---- Controller mapping (single place to adjust) ----------------------------
// D-pad Up raises the tempo (faster, BPM up). Set false to reverse.
constexpr bool kDpadUpRaisesTempo = true;
// Brick Pro: SDL's logical A/B are swapped relative to the printed labels.
// true  = printed "A" (confirm) is reported by SDL as CONTROLLER_BUTTON_B.
// false = SDL A is the printed A.
constexpr bool kSwapAB = true;

// ---- Hold-to-repeat timing ----------------------------------------------------
constexpr uint32_t kRepeatStartMs = 400;    // first repeat after this hold time
constexpr double kRepeatSlowIntervalMs = 100.0;       // 10 / s
constexpr uint32_t kRepeatFastStartMs = 1200;
constexpr double kRepeatFastIntervalMs = 1000.0 / 30.0;  // 30 / s
constexpr uint32_t kRepeatPageStartMs = 2500;  // browser: page jumps from here
constexpr int kFastStepMultiplier = 5;
constexpr uint32_t kDetentHoldMs = 300;

class ExitHold {
public:
    bool update(bool bothHeld, bool functionHeld, uint32_t nowMs) {
        if (!bothHeld || functionHeld) {
            active_ = false;
            return false;
        }
        if (!active_) {
            active_ = true;
            started_ = nowMs;
        }
        return nowMs - started_ >= 1500U;
    }
private:
    bool active_ = false;
    uint32_t started_ = 0;
};

// ---- Tempo steps (percent) ------------------------------------------------------
constexpr double kTempoStep = 0.1;
constexpr double kTempoFineStep = 0.02;

// Time-based repeat generator: ticks depend on elapsed time only, never on how
// often poll() is called.
class HoldRepeater {
public:
    enum Stage { Slow = 0, Fast = 1, Page = 2 };

    // Starts a hold at nowMs; the caller applies the immediate first step.
    void press(int direction, uint32_t nowMs) {
        direction_ = direction;
        pressedAt_ = nowMs;
        nextTickMs_ = kRepeatStartMs;
    }
    void release() { direction_ = 0; }
    bool active() const { return direction_ != 0; }
    int direction() const { return direction_; }
    uint32_t pressedAt() const { return pressedAt_; }

    // Calls fn(direction, stage) for each repeat tick due by nowMs.
    template <typename Fn>
    void poll(uint32_t nowMs, bool allowFast, Fn&& fn) {
        if (!direction_) return;
        const double elapsed = static_cast<double>(nowMs - pressedAt_);
        int guard = 0;
        while (direction_ && nextTickMs_ <= elapsed) {
            if (++guard > 128) {  // very long stall: skip ahead, do not burst
                nextTickMs_ = elapsed;
                break;
            }
            Stage stage = Slow;
            if (allowFast && nextTickMs_ >= kRepeatPageStartMs) stage = Page;
            else if (allowFast && nextTickMs_ >= kRepeatFastStartMs) stage = Fast;
            fn(direction_, stage);
            nextTickMs_ += stage == Slow ? kRepeatSlowIntervalMs
                                         : kRepeatFastIntervalMs;
        }
    }

private:
    int direction_ = 0;
    uint32_t pressedAt_ = 0;
    double nextTickMs_ = 0.0;
};

struct TempoState {
    double percent = 0.0;
    uint32_t detentUntilMs = 0;
};

// Applies one tempo step. `repeat` ticks are swallowed while the 0.00% detent
// is holding; a fresh press always moves. Returns true if the value changed.
inline bool stepTempo(TempoState& tempo, int direction, double step, double range,
                      bool repeat, uint32_t nowMs) {
    if (repeat && tempo.percent == 0.0 && nowMs < tempo.detentUntilMs) return false;
    const double before = tempo.percent;
    double next = std::round((before + direction * step) * 100.0) / 100.0;
    next = std::clamp(next, -range, range);
    const bool crossesZero = before != 0.0 && (next == 0.0 || (before < 0.0) != (next < 0.0));
    if (crossesZero || std::abs(next) < 0.005) {
        next = 0.0;
        if (before != 0.0) tempo.detentUntilMs = nowMs + kDetentHoldMs;
    }
    tempo.percent = next;
    return next != before;
}

} // namespace brickdjp
