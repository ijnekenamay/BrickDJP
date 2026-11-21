#pragma once

#include <cstdint>

namespace djplayer::input {

// Physical controls are deliberately abstract. Platform adapters (SDL2,
// evdev) translate their own button/axis identifiers into these values so the
// mapping and command logic stays platform independent (SPEC §10.1, ARC-008).
enum class PhysicalControl : std::uint8_t {
    None = 0,
    ButtonA,
    ButtonB,
    ButtonX,
    ButtonY,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    L1,
    R1,
    L2,
    R2,
    L3,
    R3,
    Start,
    Select,
    Menu,
    LeftStickX,
    LeftStickY,
    RightStickX,
    RightStickY,
    Count
};

enum class InputEventType : std::uint8_t {
    ButtonDown,
    ButtonUp,
    AxisMotion,
    Reset,
};

// Raw platform input. `value` is 1.0 for a pressed button, 0.0 for a released
// button and the normalized axis position in [-1, 1] for axis motion.
struct InputEvent {
    std::int64_t timestamp_us{0};
    PhysicalControl control{PhysicalControl::None};
    InputEventType type{InputEventType::ButtonDown};
    float value{0.0F};
};

// Logical actions from SPEC §10.1. UI-only actions (popup open, value
// increment) are kept in the same enum so the input layer can stay the single
// place that knows about physical controls.
enum class LogicalAction : std::uint16_t {
    None = 0,
    PlayPause,
    Cue,
    SearchFwd,
    SearchRev,
    TrackNext,
    TrackPrev,
    TempoUp,
    TempoDown,
    TempoRange,
    TempoReset,
    MasterTempo,
    KeyShiftUp,
    KeyShiftDown,
    KeyShiftReset,
    JogMode,
    JogTouch,
    JogAxis,
    ZoomAxis,
    LoopIn,
    LoopOut,
    Loop4,
    Loop8,
    LoopAuto1,
    LoopAuto2,
    LoopAuto4,
    LoopAuto8,
    LoopAuto16,
    LoopAuto32,
    ReloopExit,
    LoopHalf,
    LoopDouble,
    BeatJumpFwd,
    BeatJumpRev,
    BeatJumpValueUp,
    BeatJumpValueDown,
    HotCueA,
    HotCueB,
    HotCueC,
    HotCueD,
    HotCueE,
    HotCueF,
    HotCueG,
    HotCueH,
    HotCueCall,
    HotCueDelete,
    Call,
    Delete,
    Memory,
    CueLoopCallPrev,
    CueLoopCallNext,
    Quantize,
    Slip,
    DirectionRev,
    DirectionSlipRev,
    TimeMode,
    AutoCue,
    Browse,
    Source,
    Shortcut,
    Utility,
    Recent,
    Back,
    SelectorUp,
    SelectorDown,
    SelectorLeft,
    SelectorRight,
    SelectorPress,
    SelectorLongPress,
    ZoomGridToggle,
    OverviewScrub,
    OpenBeatLoopPopup,
    OpenBeatJumpPopup,
    OpenKeyShiftPopup,
    BeatSync,
    Master,
    InstantDoubles,
    // Browse mode specific actions
    Sort,
    Info,
    FontSize,
    Filter,
};

enum class ActionEventType : std::uint8_t {
    Press,
    Release,
    Repeat,
    Trigger,
    Axis,
};

// Logical input event. Edge-triggered actions keep both Press and Release so
// the audio side can implement CUE sampling, hot-cue preview and latch rules
// (CUE-002, HC-004). `value` carries an axis position, a repeat multiplier or
// a hot-cue slot index where applicable.
struct ActionEvent {
    std::int64_t timestamp_us{0};
    LogicalAction action{LogicalAction::None};
    ActionEventType type{ActionEventType::Trigger};
    float value{0.0F};
};

enum class InputLayer : std::uint8_t {
    Base = 0,
    Shift,
    HotCue,
    Loop,
    Jump,
    Browse,
    Count
};

// Modifier state is tracked separately from the layer. The Select key is not a
// layer; it is the DELETE modifier used inside the HOT CUE and LOOP layers.
struct ModifierState {
    bool shift{false};   // L1
    bool hot_cue{false}; // R1
    bool loop{false};    // L2
    bool jump{false};    // R2
    bool remove{false};  // SELECT
};

// Fixed priority. When several layer keys are held at once, the loop layer
// wins, then jump, then hot cue, then shift. This makes the documented
// combinations work: R1 + L1 stays in HOT CUE (CALL) and R1 + SELECT stays in
// HOT CUE (DELETE).
[[nodiscard]] InputLayer resolveLayer(const ModifierState& state) noexcept;

[[nodiscard]] const char* toString(LogicalAction action) noexcept;
[[nodiscard]] const char* toString(InputLayer layer) noexcept;
[[nodiscard]] const char* toString(PhysicalControl control) noexcept;

}  // namespace djplayer::input
