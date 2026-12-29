#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace brickdjp {

enum class InputButton : uint8_t {
    A, B, X, Y, Up, Down, Left, Right, L1, R1, L2, R2,
    StickUp, StickDown, StickLeft, StickRight, R3, Select, Start
};
enum class InputAction : uint8_t {
    Play, Cue, Tap, Quantize, TempoUp, TempoDown, JumpLeft, JumpRight,
    BendDown, BendUp, HotA, HotB, HotC, HotD, Loop,
    LoopDouble, LoopHalf, JumpLess, JumpMore, Page, Range, Browse,
    FineUp, FineDown, GridLeft, GridRight, BpmDown, BpmUp,
    BpmDouble, BpmHalf, DeleteA, DeleteB, DeleteC, DeleteD,
    ClearBpm, Settings, Tuner, Exit, None, ReturnToStart,
    KeyDown, KeyUp, KeyReset, WaveZoomIn, WaveZoomOut
};
enum InputModifier : uint8_t {
    NoModifier = 0, FunctionModifier = 1, L2Modifier = 2, SelectModifier = 4
};

struct InputBinding {
    uint8_t modifiers;
    InputButton button;
    InputAction action;
    const char* input;
    const char* deck;
    const char* browser;
};

inline constexpr InputBinding kInputMap[] = {
    {0, InputButton::A, InputAction::Play, "A", "Play / pause", "Open folder / load track"},
    {0, InputButton::B, InputAction::Cue, "B", "Cue / hold to preview", "Parent folder / close"},
    {0, InputButton::X, InputAction::Tap, "X", "Tap BPM", "Add / create / remove"},
    {0, InputButton::Y, InputAction::Quantize, "Y", "Toggle Quantize", "Move playlist track"},
    {0, InputButton::Up, InputAction::TempoUp, "D-pad Up", "Tempo +", "Scroll up"},
    {0, InputButton::Down, InputAction::TempoDown, "D-pad Down", "Tempo -", "Scroll down"},
    {0, InputButton::Left, InputAction::JumpLeft, "D-pad Left", "Beat jump backward", "-"},
    {0, InputButton::Right, InputAction::JumpRight, "D-pad Right", "Beat jump forward", "-"},
    {0, InputButton::L1, InputAction::BendDown, "L1", "Pitch bend -", "Previous page"},
    {0, InputButton::R1, InputAction::BendUp, "R1", "Pitch bend +", "Next page"},
    {0, InputButton::L2, InputAction::None, "L2", "-", "Previous group"},
    {L2Modifier, InputButton::A, InputAction::HotA, "L2 + A", "Hot Cue A / E", "-"},
    {L2Modifier, InputButton::B, InputAction::HotB, "L2 + B", "Hot Cue B / F", "-"},
    {L2Modifier, InputButton::X, InputAction::HotC, "L2 + X", "Hot Cue C / G", "-"},
    {L2Modifier, InputButton::Y, InputAction::HotD, "L2 + Y", "Hot Cue D / H", "-"},
    {0, InputButton::R2, InputAction::Loop, "R2", "Loop IN / OUT / EXIT / RELOOP (release)", "Next group"},
    {0, InputButton::StickUp, InputAction::LoopDouble, "Right stick Up", "Loop length x2", "-"},
    {0, InputButton::StickDown, InputAction::LoopHalf, "Right stick Down", "Loop length /2", "-"},
    {0, InputButton::StickLeft, InputAction::JumpLess, "Right stick Left", "Select fewer beats", "-"},
    {0, InputButton::StickRight, InputAction::JumpMore, "Right stick Right", "Select more beats", "-"},
    {0, InputButton::R3, InputAction::Page, "R3", "Hot Cue page A-D / E-H", "-"},
    {0, InputButton::Select, InputAction::Range, "Select", "Cycle tempo range", "Files / Playlists"},
    {0, InputButton::Start, InputAction::Browse, "Start", "Open browser", "Close browser"},
    {FunctionModifier, InputButton::Up, InputAction::FineUp, "Function + Up", "Fine tempo +0.02%", "-"},
    {FunctionModifier, InputButton::Down, InputAction::FineDown, "Function + Down", "Fine tempo -0.02%", "-"},
    {FunctionModifier, InputButton::Left, InputAction::GridLeft, "Function + Left", "Grid -1 ms (hold: -10 ms)", "-"},
    {FunctionModifier, InputButton::Right, InputAction::GridRight, "Function + Right", "Grid +1 ms (hold: +10 ms)", "-"},
    {FunctionModifier, InputButton::L1, InputAction::BpmDown, "Function + L1", "BPM -0.01 (hold: -0.1)", "-"},
    {FunctionModifier, InputButton::R1, InputAction::BpmUp, "Function + R1", "BPM +0.01 (hold: +0.1)", "-"},
    {FunctionModifier, InputButton::X, InputAction::BpmDouble, "Function + X", "BPM x2", "-"},
    {FunctionModifier, InputButton::Y, InputAction::BpmHalf, "Function + Y", "BPM /2", "-"},
    {FunctionModifier | L2Modifier, InputButton::A, InputAction::DeleteA, "Function + L2 + A", "Delete Hot Cue A / E", "-"},
    {FunctionModifier | L2Modifier, InputButton::B, InputAction::DeleteB, "Function + L2 + B", "Delete Hot Cue B / F", "-"},
    {FunctionModifier | L2Modifier, InputButton::X, InputAction::DeleteC, "Function + L2 + X", "Delete Hot Cue C / G", "-"},
    {FunctionModifier | L2Modifier, InputButton::Y, InputAction::DeleteD, "Function + L2 + Y", "Delete Hot Cue D / H", "-"},
    {FunctionModifier, InputButton::B, InputAction::ClearBpm, "Function + B (hold 1 s)", "Clear BPM", "-"},
    {FunctionModifier, InputButton::A, InputAction::Tuner, "Function + A", "Club Sound Tuner", "Club Sound Tuner"},
    {FunctionModifier, InputButton::Start, InputAction::Settings, "Function + Start", "Settings", "Settings"},
    {SelectModifier, InputButton::Start, InputAction::Exit, "Start + Select (hold 1.5 s)", "Quit", "Quit"},
    {FunctionModifier, InputButton::Select, InputAction::ReturnToStart, "Function + Select", "Return to first beat", "-"},
    {FunctionModifier, InputButton::StickLeft, InputAction::KeyDown, "Function + Right stick Left", "Key shift -1 semitone", "-"},
    {FunctionModifier, InputButton::StickRight, InputAction::KeyUp, "Function + Right stick Right", "Key shift +1 semitone", "-"},
    {FunctionModifier, InputButton::R3, InputAction::KeyReset, "Function + R3", "Key shift reset", "-"},
    {FunctionModifier, InputButton::StickUp, InputAction::WaveZoomIn, "Function + Right stick Up", "Waveform zoom in", "-"},
    {FunctionModifier, InputButton::StickDown, InputAction::WaveZoomOut, "Function + Right stick Down", "Waveform zoom out", "-"},
};

inline const InputBinding* findInputBinding(uint8_t modifiers, InputButton button) {
    for (const auto& binding : kInputMap) {
        if (binding.modifiers == modifiers && binding.button == button) return &binding;
    }
    return nullptr;
}

// Runtime-remappable deck bindings. Browser / Settings / Tuner navigation
// stays fixed so a bad mapping can never lock the user out of this page;
// the deck actions themselves (including Browse / Settings / Tuner) move.
struct KeyBinding {
    uint8_t modifiers = 0;
    InputButton button = InputButton::A;
    InputAction action = InputAction::None;
};

inline constexpr std::size_t kKeyBindingCount =
    sizeof(kInputMap) / sizeof(kInputMap[0]);
using KeyMap = std::array<KeyBinding, kKeyBindingCount>;
inline constexpr int kInputButtonCount = 19;

inline KeyMap defaultKeyMap() {
    KeyMap map{};
    for (std::size_t i = 0; i < kKeyBindingCount; ++i) {
        map[i] = {kInputMap[i].modifiers, kInputMap[i].button,
                  kInputMap[i].action};
    }
    return map;
}

inline bool keyActionRemappable(InputAction action) {
    return action != InputAction::None && action != InputAction::Exit;
}

inline const KeyBinding* findKeyBinding(const KeyMap& map, uint8_t modifiers,
                                        InputButton button) {
    for (const auto& binding : map) {
        if (binding.modifiers == modifiers && binding.button == button)
            return &binding;
    }
    return nullptr;
}

inline const KeyBinding* findActionBinding(const KeyMap& map,
                                           InputAction action) {
    for (const auto& binding : map) {
        if (binding.action == action) return &binding;
    }
    return nullptr;
}

inline bool validKeyMap(const KeyMap& map) {
    for (std::size_t i = 0; i < map.size(); ++i) {
        const KeyBinding& binding = map[i];
        if (binding.action != kInputMap[i].action) return false;
        if (binding.modifiers & ~static_cast<uint8_t>(
                FunctionModifier | L2Modifier | SelectModifier)) return false;
        if (static_cast<int>(binding.button) >= kInputButtonCount)
            return false;
        for (std::size_t j = i + 1; j < map.size(); ++j) {
            if (map[j].modifiers == binding.modifiers &&
                map[j].button == binding.button) return false;
        }
    }
    return true;
}

// Assign an action to a chord. If another action already owns the chord,
// the two actions swap chords, so no action is ever left unbound.
// Returns the swapped action, or None when the chord was free / unchanged.
inline InputAction assignKeyBinding(KeyMap& map, InputAction action,
                                    uint8_t modifiers, InputButton button) {
    KeyBinding* target = nullptr;
    KeyBinding* conflict = nullptr;
    for (auto& binding : map) {
        if (binding.action == action) target = &binding;
        if (binding.modifiers == modifiers && binding.button == button)
            conflict = &binding;
    }
    if (!target) return InputAction::None;
    if (conflict == target) return InputAction::None;
    const uint8_t oldModifiers = target->modifiers;
    const InputButton oldButton = target->button;
    target->modifiers = modifiers;
    target->button = button;
    if (!conflict) return InputAction::None;
    conflict->modifiers = oldModifiers;
    conflict->button = oldButton;
    return conflict->action;
}

inline const char* inputButtonName(InputButton button) {
    switch (button) {
        case InputButton::A: return "A";
        case InputButton::B: return "B";
        case InputButton::X: return "X";
        case InputButton::Y: return "Y";
        case InputButton::Up: return "UP";
        case InputButton::Down: return "DOWN";
        case InputButton::Left: return "LEFT";
        case InputButton::Right: return "RIGHT";
        case InputButton::L1: return "L1";
        case InputButton::R1: return "R1";
        case InputButton::L2: return "L2";
        case InputButton::R2: return "R2";
        case InputButton::StickUp: return "R-STICK UP";
        case InputButton::StickDown: return "R-STICK DOWN";
        case InputButton::StickLeft: return "R-STICK LEFT";
        case InputButton::StickRight: return "R-STICK RIGHT";
        case InputButton::R3: return "R3";
        case InputButton::Select: return "SELECT";
        case InputButton::Start: return "START";
    }
    return "?";
}

inline std::string keyBindingLabel(const KeyBinding& binding) {
    std::string label;
    if (binding.modifiers & FunctionModifier) label += "FN + ";
    if (binding.modifiers & L2Modifier) label += "L2 + ";
    if (binding.modifiers & SelectModifier) label += "SELECT + ";
    label += inputButtonName(binding.button);
    return label;
}

inline const char* inputActionName(InputAction action) {
    switch (action) {
        case InputAction::Play: return "PLAY / PAUSE";
        case InputAction::Cue: return "CUE PREVIEW";
        case InputAction::Tap: return "TAP BPM";
        case InputAction::Quantize: return "QUANTIZE";
        case InputAction::TempoUp: return "TEMPO +";
        case InputAction::TempoDown: return "TEMPO -";
        case InputAction::JumpLeft: return "BEAT JUMP BACK";
        case InputAction::JumpRight: return "BEAT JUMP FWD";
        case InputAction::BendDown: return "PITCH BEND -";
        case InputAction::BendUp: return "PITCH BEND +";
        case InputAction::HotA: return "HOT CUE A / E";
        case InputAction::HotB: return "HOT CUE B / F";
        case InputAction::HotC: return "HOT CUE C / G";
        case InputAction::HotD: return "HOT CUE D / H";
        case InputAction::Loop: return "LOOP";
        case InputAction::LoopDouble: return "LOOP LENGTH x2";
        case InputAction::LoopHalf: return "LOOP LENGTH /2";
        case InputAction::JumpLess: return "JUMP BEATS -";
        case InputAction::JumpMore: return "JUMP BEATS +";
        case InputAction::Page: return "HOT CUE PAGE";
        case InputAction::Range: return "TEMPO RANGE";
        case InputAction::Browse: return "BROWSER";
        case InputAction::FineUp: return "FINE TEMPO +";
        case InputAction::FineDown: return "FINE TEMPO -";
        case InputAction::GridLeft: return "GRID -1 MS";
        case InputAction::GridRight: return "GRID +1 MS";
        case InputAction::BpmDown: return "BPM -0.01";
        case InputAction::BpmUp: return "BPM +0.01";
        case InputAction::BpmDouble: return "BPM x2";
        case InputAction::BpmHalf: return "BPM /2";
        case InputAction::DeleteA: return "DELETE HOT CUE A / E";
        case InputAction::DeleteB: return "DELETE HOT CUE B / F";
        case InputAction::DeleteC: return "DELETE HOT CUE C / G";
        case InputAction::DeleteD: return "DELETE HOT CUE D / H";
        case InputAction::ReturnToStart: return "RETURN TO FIRST BEAT";
        case InputAction::KeyDown: return "KEY SHIFT -1";
        case InputAction::KeyUp: return "KEY SHIFT +1";
        case InputAction::KeyReset: return "KEY SHIFT RESET";
        case InputAction::WaveZoomIn: return "WAVEFORM ZOOM IN";
        case InputAction::WaveZoomOut: return "WAVEFORM ZOOM OUT";
        case InputAction::ClearBpm: return "CLEAR BPM (HOLD)";
        case InputAction::Settings: return "SETTINGS";
        case InputAction::Tuner: return "CLUB SOUND TUNER";
        case InputAction::Exit: return "QUIT";
        case InputAction::None: return "-";
    }
    return "?";
}

} // namespace brickdjp
