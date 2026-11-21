#include "core/input/InputProcessor.h"

namespace djplayer::input {
namespace {

std::optional<LogicalAction> longPressAction(
    PhysicalControl control,
    InputLayer layer) noexcept {
    if (layer != InputLayer::Base) {
        return std::nullopt;
    }
    if (control == PhysicalControl::L3) {
        return LogicalAction::ZoomGridToggle;
    }
    if (control == PhysicalControl::Menu) {
        return LogicalAction::Utility;
    }
    return std::nullopt;
}

}  // namespace

InputProcessor::PressState& InputProcessor::stateFor(
    PhysicalControl control) noexcept {
    return presses_[static_cast<std::size_t>(control)];
}

void InputProcessor::updateModifier(PhysicalControl control,
                                    bool pressed) noexcept {
    switch (control) {
        case PhysicalControl::L1:
            modifiers_.shift = pressed;
            break;
        case PhysicalControl::R1:
            modifiers_.hot_cue = pressed;
            break;
        case PhysicalControl::L2:
            modifiers_.loop = pressed;
            break;
        case PhysicalControl::R2:
            modifiers_.jump = pressed;
            break;
        case PhysicalControl::Select:
            modifiers_.remove = pressed;
            break;
        default:
            break;
    }
}

void InputProcessor::updateLayer() noexcept {
    if (browse_mode_) {
        layer_ = InputLayer::Browse;
    } else {
        layer_ = resolveLayer(modifiers_);
    }
}

void InputProcessor::onEvent(const InputEvent& event,
                             std::vector<ActionEvent>& out) {
    switch (event.type) {
        case InputEventType::ButtonDown:
            handleButtonDown(event, out);
            break;
        case InputEventType::ButtonUp:
            handleButtonUp(event, out);
            break;
        case InputEventType::AxisMotion:
            handleAxis(event, out);
            break;
        case InputEventType::Reset:
            releaseAll(event.timestamp_us, out);
            break;
    }
}

void InputProcessor::handleButtonDown(const InputEvent& event,
                                      std::vector<ActionEvent>& out) {
    if (event.control == PhysicalControl::None ||
        event.control == PhysicalControl::Count) {
        return;
    }

    PressState& state = stateFor(event.control);
    if (state.active) {
        return;
    }

    state = PressState{};
    state.active = true;
    state.pressed_at_us = event.timestamp_us;

    if (InputMapper::isModifier(event.control)) {
        state.is_modifier = true;

        // A modifier can also be a layer action (R1 is RELOOP/EXIT while the
        // LOOP layer is held, SELECT is SLIP REV while SHIFT is held). Resolve
        // it before the modifier state changes the active layer.
        if (const auto mapped =
                mapper_.map(event.control, layer_, modifiers_)) {
            state.has_action = true;
            state.action = mapped->action;
            state.value = mapped->value;
            out.push_back(ActionEvent{event.timestamp_us,
                                      mapped->action,
                                      ActionEventType::Press,
                                      mapped->value});
        }

        updateModifier(event.control, true);
        updateLayer();
        return;
    }

    const auto mapped = mapper_.map(event.control, layer_, modifiers_);
    if (!mapped) {
        return;
    }

    state.has_action = true;
    state.action = mapped->action;
    state.value = mapped->value;

    if (const auto long_action = longPressAction(event.control, layer_)) {
        state.has_long_press = true;
        state.long_action = *long_action;
        return;
    }

    out.push_back(ActionEvent{event.timestamp_us,
                              mapped->action,
                              ActionEventType::Press,
                              mapped->value});

    if (InputMapper::isRepeatable(mapped->action)) {
        state.repeatable = true;
        state.next_repeat_us = event.timestamp_us + kRepeatDelayUs;
    }
}

void InputProcessor::handleButtonUp(const InputEvent& event,
                                    std::vector<ActionEvent>& out) {
    if (event.control == PhysicalControl::None ||
        event.control == PhysicalControl::Count) {
        return;
    }

    PressState& state = stateFor(event.control);
    if (!state.active) {
        return;
    }

    if (state.is_modifier) {
        updateModifier(event.control, false);
        updateLayer();
        if (state.has_action) {
            out.push_back(ActionEvent{event.timestamp_us,
                                      state.action,
                                      ActionEventType::Release,
                                      state.value});
        }
        state = PressState{};
        return;
    }

    if (state.has_long_press) {
        if (!state.long_press_fired) {
            out.push_back(ActionEvent{event.timestamp_us,
                                      state.action,
                                      ActionEventType::Trigger,
                                      state.value});
        }
    } else if (state.has_action) {
        out.push_back(ActionEvent{event.timestamp_us,
                                  state.action,
                                  ActionEventType::Release,
                                  state.value});
    }

    state = PressState{};
}

void InputProcessor::handleAxis(const InputEvent& event,
                                std::vector<ActionEvent>& out) {
    const auto mapped = mapper_.map(event.control, layer_, modifiers_);
    if (!mapped) {
        return;
    }
    out.push_back(ActionEvent{event.timestamp_us,
                              mapped->action,
                              ActionEventType::Axis,
                              event.value});
}

void InputProcessor::tick(std::int64_t now_us,
                          std::vector<ActionEvent>& out) {
    for (std::size_t index = 0;
         index < static_cast<std::size_t>(PhysicalControl::Count);
         ++index) {
        PressState& state = presses_[index];
        if (!state.active || state.is_modifier) {
            continue;
        }

        if (state.has_long_press && !state.long_press_fired &&
            now_us - state.pressed_at_us >= kLongPressUs) {
            state.long_press_fired = true;
            out.push_back(ActionEvent{now_us,
                                      state.long_action,
                                      ActionEventType::Trigger,
                                      0.0F});
        }

        if (!state.repeatable) {
            continue;
        }

        while (now_us >= state.next_repeat_us) {
            const bool accelerated =
                now_us - state.pressed_at_us >= kRepeatAccelerateUs;
            out.push_back(ActionEvent{
                state.next_repeat_us,
                state.action,
                ActionEventType::Repeat,
                accelerated ? 10.0F : 1.0F});
            state.next_repeat_us += kRepeatIntervalUs;
        }
    }
}

void InputProcessor::releaseAll(std::int64_t now_us,
                                std::vector<ActionEvent>& out) {
    for (std::size_t index = 0;
         index < static_cast<std::size_t>(PhysicalControl::Count);
         ++index) {
        PressState& state = presses_[index];
        if (!state.active) {
            continue;
        }
        if (state.has_action && !state.has_long_press) {
            out.push_back(ActionEvent{now_us,
                                      state.action,
                                      ActionEventType::Release,
                                      state.value});
        }
        state = PressState{};
    }
    modifiers_ = ModifierState{};
    updateLayer();
}

}  // namespace djplayer::input
