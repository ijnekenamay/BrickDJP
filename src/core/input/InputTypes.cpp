#include "core/input/InputTypes.h"

namespace djplayer::input {

InputLayer resolveLayer(const ModifierState& state) noexcept {
    if (state.loop) {
        return InputLayer::Loop;
    }
    if (state.jump) {
        return InputLayer::Jump;
    }
    if (state.hot_cue) {
        return InputLayer::HotCue;
    }
    if (state.shift) {
        return InputLayer::Shift;
    }
    return InputLayer::Base;
}

const char* toString(LogicalAction action) noexcept {
    switch (action) {
        case LogicalAction::None:
            return "None";
        case LogicalAction::PlayPause:
            return "PLAY_PAUSE";
        case LogicalAction::Cue:
            return "CUE";
        case LogicalAction::SearchFwd:
            return "SEARCH_FWD";
        case LogicalAction::SearchRev:
            return "SEARCH_REV";
        case LogicalAction::TrackNext:
            return "TRACK_NEXT";
        case LogicalAction::TrackPrev:
            return "TRACK_PREV";
        case LogicalAction::TempoUp:
            return "TEMPO_UP";
        case LogicalAction::TempoDown:
            return "TEMPO_DOWN";
        case LogicalAction::TempoRange:
            return "TEMPO_RANGE";
        case LogicalAction::TempoReset:
            return "TEMPO_RESET";
        case LogicalAction::MasterTempo:
            return "MASTER_TEMPO";
        case LogicalAction::KeyShiftUp:
            return "KEY_SHIFT_UP";
        case LogicalAction::KeyShiftDown:
            return "KEY_SHIFT_DOWN";
        case LogicalAction::KeyShiftReset:
            return "KEY_SHIFT_RESET";
        case LogicalAction::JogMode:
            return "JOG_MODE";
        case LogicalAction::JogTouch:
            return "JOG_TOUCH";
        case LogicalAction::JogAxis:
            return "JOG_AXIS";
        case LogicalAction::ZoomAxis:
            return "ZOOM_AXIS";
        case LogicalAction::LoopIn:
            return "LOOP_IN";
        case LogicalAction::LoopOut:
            return "LOOP_OUT";
        case LogicalAction::Loop4:
            return "LOOP_4";
        case LogicalAction::Loop8:
            return "LOOP_8";
        case LogicalAction::LoopAuto1:
            return "LOOP_AUTO_1";
        case LogicalAction::LoopAuto2:
            return "LOOP_AUTO_2";
        case LogicalAction::LoopAuto4:
            return "LOOP_AUTO_4";
        case LogicalAction::LoopAuto8:
            return "LOOP_AUTO_8";
        case LogicalAction::LoopAuto16:
            return "LOOP_AUTO_16";
        case LogicalAction::LoopAuto32:
            return "LOOP_AUTO_32";
        case LogicalAction::ReloopExit:
            return "RELOOP_EXIT";
        case LogicalAction::LoopHalf:
            return "LOOP_HALF";
        case LogicalAction::LoopDouble:
            return "LOOP_DOUBLE";
        case LogicalAction::BeatJumpFwd:
            return "BEAT_JUMP_FWD";
        case LogicalAction::BeatJumpRev:
            return "BEAT_JUMP_REV";
        case LogicalAction::BeatJumpValueUp:
            return "BEAT_JUMP_VALUE_UP";
        case LogicalAction::BeatJumpValueDown:
            return "BEAT_JUMP_VALUE_DOWN";
        case LogicalAction::HotCueA:
            return "HOT_CUE_A";
        case LogicalAction::HotCueB:
            return "HOT_CUE_B";
        case LogicalAction::HotCueC:
            return "HOT_CUE_C";
        case LogicalAction::HotCueD:
            return "HOT_CUE_D";
        case LogicalAction::HotCueE:
            return "HOT_CUE_E";
        case LogicalAction::HotCueF:
            return "HOT_CUE_F";
        case LogicalAction::HotCueG:
            return "HOT_CUE_G";
        case LogicalAction::HotCueH:
            return "HOT_CUE_H";
        case LogicalAction::HotCueCall:
            return "HOT_CUE_CALL";
        case LogicalAction::HotCueDelete:
            return "HOT_CUE_DELETE";
        case LogicalAction::Call:
            return "CALL";
        case LogicalAction::Delete:
            return "DELETE";
        case LogicalAction::Memory:
            return "MEMORY";
        case LogicalAction::CueLoopCallPrev:
            return "CUE_LOOP_CALL_PREV";
        case LogicalAction::CueLoopCallNext:
            return "CUE_LOOP_CALL_NEXT";
        case LogicalAction::Quantize:
            return "QUANTIZE";
        case LogicalAction::Slip:
            return "SLIP";
        case LogicalAction::DirectionRev:
            return "DIRECTION_REV";
        case LogicalAction::DirectionSlipRev:
            return "DIRECTION_SLIP_REV";
        case LogicalAction::TimeMode:
            return "TIME_MODE";
        case LogicalAction::AutoCue:
            return "AUTO_CUE";
        case LogicalAction::Browse:
            return "BROWSE";
        case LogicalAction::Source:
            return "SOURCE";
        case LogicalAction::Shortcut:
            return "SHORTCUT";
        case LogicalAction::Utility:
            return "UTILITY";
        case LogicalAction::Recent:
            return "RECENT";
        case LogicalAction::Back:
            return "BACK";
        case LogicalAction::SelectorUp:
            return "SELECTOR_UP";
        case LogicalAction::SelectorDown:
            return "SELECTOR_DOWN";
        case LogicalAction::SelectorLeft:
            return "SELECTOR_LEFT";
        case LogicalAction::SelectorRight:
            return "SELECTOR_RIGHT";
        case LogicalAction::SelectorPress:
            return "SELECTOR_PRESS";
        case LogicalAction::SelectorLongPress:
            return "SELECTOR_LONG_PRESS";
        case LogicalAction::ZoomGridToggle:
            return "ZOOM_GRID_TOGGLE";
        case LogicalAction::OverviewScrub:
            return "OVERVIEW_SCRUB";
        case LogicalAction::OpenBeatLoopPopup:
            return "OPEN_BEAT_LOOP_POPUP";
        case LogicalAction::OpenBeatJumpPopup:
            return "OPEN_BEAT_JUMP_POPUP";
        case LogicalAction::OpenKeyShiftPopup:
            return "OPEN_KEY_SHIFT_POPUP";
        case LogicalAction::BeatSync:
            return "BEAT_SYNC";
        case LogicalAction::Master:
            return "MASTER";
        case LogicalAction::InstantDoubles:
            return "INSTANT_DOUBLES";
        // Browse mode actions
        case LogicalAction::Sort:
            return "SORT";
        case LogicalAction::Info:
            return "INFO";
        case LogicalAction::FontSize:
            return "FONT_SIZE";
        case LogicalAction::Filter:
            return "FILTER";
    }
    return "Unknown";
}

const char* toString(InputLayer layer) noexcept {
    switch (layer) {
        case InputLayer::Base:
            return "BASE";
        case InputLayer::Shift:
            return "SHIFT";
        case InputLayer::HotCue:
            return "HOT CUE";
        case InputLayer::Loop:
            return "LOOP";
        case InputLayer::Jump:
            return "JUMP";
        case InputLayer::Browse:
            return "BROWSE";
        case InputLayer::Count:
            break;
    }
    return "Unknown";
}

const char* toString(PhysicalControl control) noexcept {
    switch (control) {
        case PhysicalControl::None:
            return "None";
        case PhysicalControl::ButtonA:
            return "A";
        case PhysicalControl::ButtonB:
            return "B";
        case PhysicalControl::ButtonX:
            return "X";
        case PhysicalControl::ButtonY:
            return "Y";
        case PhysicalControl::DpadUp:
            return "DPAD_UP";
        case PhysicalControl::DpadDown:
            return "DPAD_DOWN";
        case PhysicalControl::DpadLeft:
            return "DPAD_LEFT";
        case PhysicalControl::DpadRight:
            return "DPAD_RIGHT";
        case PhysicalControl::L1:
            return "L1";
        case PhysicalControl::R1:
            return "R1";
        case PhysicalControl::L2:
            return "L2";
        case PhysicalControl::R2:
            return "R2";
        case PhysicalControl::L3:
            return "L3";
        case PhysicalControl::R3:
            return "R3";
        case PhysicalControl::Start:
            return "START";
        case PhysicalControl::Select:
            return "SELECT";
        case PhysicalControl::Menu:
            return "MENU";
        case PhysicalControl::LeftStickX:
            return "LEFT_STICK_X";
        case PhysicalControl::LeftStickY:
            return "LEFT_STICK_Y";
        case PhysicalControl::RightStickX:
            return "RIGHT_STICK_X";
        case PhysicalControl::RightStickY:
            return "RIGHT_STICK_Y";
        case PhysicalControl::Count:
            break;
    }
    return "Unknown";
}

}  // namespace djplayer::input
