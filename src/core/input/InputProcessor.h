#pragma once

#include "core/input/InputMapper.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace djplayer::input {

// Converts timestamped raw input into layer-aware logical actions.
//
// This class is not real-time safe (it may append to a vector) and belongs on
// the dedicated Input thread or the host simulator loop. It keeps edge-trigger
// Press/Release pairs, detects long presses and generates accelerated repeat
// events for held step controls (INP-001, INP-003, ARC-010).
class InputProcessor {
public:
    static constexpr std::int64_t kLongPressUs = 400'000;
    static constexpr std::int64_t kRepeatDelayUs = 300'000;
    static constexpr std::int64_t kRepeatIntervalUs = 60'000;
    static constexpr std::int64_t kRepeatAccelerateUs = 1'500'000;

    void onEvent(const InputEvent& event, std::vector<ActionEvent>& out);
    void tick(std::int64_t now_us, std::vector<ActionEvent>& out);
    void releaseAll(std::int64_t now_us, std::vector<ActionEvent>& out);

    [[nodiscard]] InputLayer layer() const noexcept { return layer_; }
    [[nodiscard]] const ModifierState& modifiers() const noexcept {
        return modifiers_;
    }

    void setBrowseMode(bool enabled) noexcept { browse_mode_ = enabled; }

private:
    struct PressState {
        bool active{false};
        bool is_modifier{false};
        bool has_action{false};
        bool has_long_press{false};
        bool long_press_fired{false};
        bool repeatable{false};
        std::int64_t pressed_at_us{0};
        std::int64_t next_repeat_us{0};
        LogicalAction action{LogicalAction::None};
        LogicalAction long_action{LogicalAction::None};
        float value{0.0F};
    };

    void handleButtonDown(const InputEvent& event,
                          std::vector<ActionEvent>& out);
    void handleButtonUp(const InputEvent& event,
                        std::vector<ActionEvent>& out);
    void handleAxis(const InputEvent& event, std::vector<ActionEvent>& out);
    void updateModifier(PhysicalControl control, bool pressed) noexcept;
    void updateLayer() noexcept;
    [[nodiscard]] PressState& stateFor(PhysicalControl control) noexcept;

    InputMapper mapper_{};
    ModifierState modifiers_{};
    InputLayer layer_{InputLayer::Base};
    bool browse_mode_{false};
    std::array<PressState,
               static_cast<std::size_t>(PhysicalControl::Count)>
        presses_{};
};

}  // namespace djplayer::input
