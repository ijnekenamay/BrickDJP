#pragma once

#include <array>
#include <cstdint>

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
    ClearBpm, Settings, Tuner, Exit, None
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
};

inline const InputBinding* findInputBinding(uint8_t modifiers, InputButton button) {
    for (const auto& binding : kInputMap) {
        if (binding.modifiers == modifiers && binding.button == button) return &binding;
    }
    return nullptr;
}

} // namespace brickdjp
