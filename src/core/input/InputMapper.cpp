#include "core/input/InputMapper.h"

namespace djplayer::input {
namespace {

MappedAction make(LogicalAction action, float value = 0.0F) noexcept {
    return MappedAction{action, value};
}

std::optional<MappedAction> hotCueAction(
    PhysicalControl control,
    const ModifierState& modifiers) noexcept {
    float slot = -1.0F;
    LogicalAction direct = LogicalAction::None;
    switch (control) {
        case PhysicalControl::ButtonA:
            slot = 0.0F;
            direct = LogicalAction::HotCueA;
            break;
        case PhysicalControl::ButtonB:
            slot = 1.0F;
            direct = LogicalAction::HotCueB;
            break;
        case PhysicalControl::ButtonX:
            slot = 2.0F;
            direct = LogicalAction::HotCueC;
            break;
        case PhysicalControl::ButtonY:
            slot = 3.0F;
            direct = LogicalAction::HotCueD;
            break;
        case PhysicalControl::DpadUp:
            slot = 4.0F;
            direct = LogicalAction::HotCueE;
            break;
        case PhysicalControl::DpadRight:
            slot = 5.0F;
            direct = LogicalAction::HotCueF;
            break;
        case PhysicalControl::DpadDown:
            slot = 6.0F;
            direct = LogicalAction::HotCueG;
            break;
        case PhysicalControl::DpadLeft:
            slot = 7.0F;
            direct = LogicalAction::HotCueH;
            break;
        default:
            return std::nullopt;
    }

    if (modifiers.remove) {
        return make(LogicalAction::HotCueDelete, slot);
    }
    if (modifiers.shift) {
        return make(LogicalAction::HotCueCall, slot);
    }
    return make(direct);
}

std::optional<MappedAction> mapBase(PhysicalControl control) noexcept {
    switch (control) {
        case PhysicalControl::ButtonA:
            return make(LogicalAction::PlayPause);
        case PhysicalControl::ButtonB:
            return make(LogicalAction::Cue);
        case PhysicalControl::ButtonX:
            return make(LogicalAction::MasterTempo);
        case PhysicalControl::ButtonY:
            return make(LogicalAction::JogMode);
        case PhysicalControl::DpadUp:
            return make(LogicalAction::TempoUp);
        case PhysicalControl::DpadDown:
            return make(LogicalAction::TempoDown);
        case PhysicalControl::DpadLeft:
            return make(LogicalAction::SearchRev);
        case PhysicalControl::DpadRight:
            return make(LogicalAction::SearchFwd);
        case PhysicalControl::L3:
            return make(LogicalAction::TempoReset);
        case PhysicalControl::R3:
            return make(LogicalAction::JogTouch);
        case PhysicalControl::Start:
            return make(LogicalAction::Browse);
        case PhysicalControl::Menu:
            return make(LogicalAction::Recent);
        case PhysicalControl::LeftStickY:
            return make(LogicalAction::ZoomAxis);
        case PhysicalControl::RightStickX:
            return make(LogicalAction::JogAxis);
        default:
            return std::nullopt;
    }
}

std::optional<MappedAction> mapShift(PhysicalControl control) noexcept {
    switch (control) {
        case PhysicalControl::ButtonA:
            return make(LogicalAction::Slip);
        case PhysicalControl::ButtonB:
            return make(LogicalAction::Quantize);
        case PhysicalControl::ButtonX:
            return make(LogicalAction::AutoCue);
        case PhysicalControl::ButtonY:
            return make(LogicalAction::TimeMode);
        case PhysicalControl::DpadUp:
            return make(LogicalAction::TempoRange, 1.0F);
        case PhysicalControl::DpadDown:
            return make(LogicalAction::TempoRange, -1.0F);
        case PhysicalControl::DpadLeft:
            return make(LogicalAction::TrackPrev);
        case PhysicalControl::DpadRight:
            return make(LogicalAction::TrackNext);
        case PhysicalControl::R3:
            return make(LogicalAction::DirectionRev);
        case PhysicalControl::Select:
            return make(LogicalAction::DirectionSlipRev);
        case PhysicalControl::Start:
            return make(LogicalAction::Source);
        case PhysicalControl::LeftStickY:
            return make(LogicalAction::ZoomAxis);
        case PhysicalControl::RightStickX:
            return make(LogicalAction::OverviewScrub);
        default:
            return std::nullopt;
    }
}

std::optional<MappedAction> mapLoop(PhysicalControl control) noexcept {
    switch (control) {
        case PhysicalControl::ButtonA:
            return make(LogicalAction::LoopIn);
        case PhysicalControl::ButtonB:
            return make(LogicalAction::LoopOut);
        case PhysicalControl::ButtonX:
            return make(LogicalAction::Loop4);
        case PhysicalControl::ButtonY:
            return make(LogicalAction::Loop8);
        case PhysicalControl::R1:
            return make(LogicalAction::ReloopExit);
        case PhysicalControl::DpadLeft:
            return make(LogicalAction::CueLoopCallPrev);
        case PhysicalControl::DpadRight:
            return make(LogicalAction::CueLoopCallNext);
        case PhysicalControl::DpadUp:
            return make(LogicalAction::Memory);
        case PhysicalControl::DpadDown:
            return make(LogicalAction::Delete);
        case PhysicalControl::L1:
            return make(LogicalAction::LoopHalf);
        case PhysicalControl::R2:
            return make(LogicalAction::LoopDouble);
        case PhysicalControl::L3:
            return make(LogicalAction::LoopAuto1);
        case PhysicalControl::L2:
            return make(LogicalAction::LoopAuto2);
        case PhysicalControl::Menu:
            return make(LogicalAction::LoopAuto4);
        case PhysicalControl::R3:
            return make(LogicalAction::LoopAuto16);
        case PhysicalControl::Select:
            return make(LogicalAction::LoopAuto32);
        default:
            return std::nullopt;
    }
}

std::optional<MappedAction> mapJump(PhysicalControl control) noexcept {
    switch (control) {
        case PhysicalControl::DpadLeft:
            return make(LogicalAction::BeatJumpRev);
        case PhysicalControl::DpadRight:
            return make(LogicalAction::BeatJumpFwd);
        case PhysicalControl::DpadUp:
            return make(LogicalAction::BeatJumpValueUp);
        case PhysicalControl::DpadDown:
            return make(LogicalAction::BeatJumpValueDown);
        case PhysicalControl::ButtonA:
            return make(LogicalAction::OpenBeatLoopPopup);
        case PhysicalControl::ButtonX:
            return make(LogicalAction::OpenBeatJumpPopup);
        case PhysicalControl::ButtonY:
            return make(LogicalAction::OpenKeyShiftPopup);
        case PhysicalControl::L1:
            return make(LogicalAction::KeyShiftUp);
        case PhysicalControl::L2:
            return make(LogicalAction::KeyShiftDown);
        case PhysicalControl::Select:
            return make(LogicalAction::KeyShiftReset);
        default:
            return std::nullopt;
    }
}

std::optional<MappedAction> mapBrowse(PhysicalControl control) noexcept {
    switch (control) {
        case PhysicalControl::DpadUp:
            return make(LogicalAction::SelectorUp);
        case PhysicalControl::DpadDown:
            return make(LogicalAction::SelectorDown);
        case PhysicalControl::DpadLeft:
            return make(LogicalAction::SelectorLeft);
        case PhysicalControl::DpadRight:
            return make(LogicalAction::SelectorRight);
        case PhysicalControl::ButtonA:
            return make(LogicalAction::SelectorPress);
        case PhysicalControl::ButtonB:
            return make(LogicalAction::Back);
        case PhysicalControl::ButtonX:
            return make(LogicalAction::Info);
        case PhysicalControl::ButtonY:
            return make(LogicalAction::Filter);
        case PhysicalControl::L1:
            return make(LogicalAction::Sort);
        case PhysicalControl::Select:
            return make(LogicalAction::FontSize);
        case PhysicalControl::Start:
            return make(LogicalAction::Browse);
        default:
            return std::nullopt;
    }
}

}  // namespace

std::optional<MappedAction> InputMapper::map(
    PhysicalControl control,
    InputLayer layer,
    const ModifierState& modifiers) const noexcept {
    switch (layer) {
        case InputLayer::Base:
            return mapBase(control);
        case InputLayer::Shift:
            return mapShift(control);
        case InputLayer::HotCue:
            return hotCueAction(control, modifiers);
        case InputLayer::Loop:
            return mapLoop(control);
        case InputLayer::Jump:
            return mapJump(control);
        case InputLayer::Browse:
            return mapBrowse(control);
        case InputLayer::Count:
            break;
    }
    return std::nullopt;
}

bool InputMapper::isModifier(PhysicalControl control) noexcept {
    switch (control) {
        case PhysicalControl::L1:
        case PhysicalControl::R1:
        case PhysicalControl::L2:
        case PhysicalControl::R2:
        case PhysicalControl::Select:
            return true;
        default:
            return false;
    }
}

bool InputMapper::isRepeatable(LogicalAction action) noexcept {
    switch (action) {
        case LogicalAction::TempoUp:
        case LogicalAction::TempoDown:
        case LogicalAction::SearchFwd:
        case LogicalAction::SearchRev:
        case LogicalAction::SelectorUp:
        case LogicalAction::SelectorDown:
        case LogicalAction::BeatJumpFwd:
        case LogicalAction::BeatJumpRev:
        case LogicalAction::BeatJumpValueUp:
        case LogicalAction::BeatJumpValueDown:
        case LogicalAction::CueLoopCallPrev:
        case LogicalAction::CueLoopCallNext:
            return true;
        default:
            return false;
    }
}

}  // namespace djplayer::input
