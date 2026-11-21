#pragma once

#include "core/input/InputTypes.h"

#include <optional>

namespace djplayer::input {

struct MappedAction {
    LogicalAction action{LogicalAction::None};
    float value{0.0F};
};

// Translates a physical control in the current layer to a logical action.
// Layer-specific assignments are intentionally strict: a control that is not
// documented for the active layer produces no action (UIUX §10.4).
class InputMapper {
public:
    [[nodiscard]] std::optional<MappedAction> map(
        PhysicalControl control,
        InputLayer layer,
        const ModifierState& modifiers) const noexcept;

    [[nodiscard]] static bool isModifier(PhysicalControl control) noexcept;
    [[nodiscard]] static bool isRepeatable(LogicalAction action) noexcept;
};

}  // namespace djplayer::input
