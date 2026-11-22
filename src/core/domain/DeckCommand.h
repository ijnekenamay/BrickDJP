#pragma once

#include "core/domain/DeckState.h"

#include <cstdint>
#include <type_traits>

namespace djplayer::domain {

enum class DeckCommandType : std::uint8_t {
    None = 0,
    PlayPause,
    CuePress,
    CueRelease,
    SeekFrame,
    TempoStep,
    TempoRangeCycle,
    TempoResetToggle,
    PitchBend,
    LoadTrack,
    UnloadTrack,
    // Search/Seek commands (SPEC §7.5)
    SeekFwd,        // Fast forward while held (SEARCH ▶▶)
    SeekRev,        // Fast rewind while held (SEARCH ◀◀)
    SeekStop,       // Stop search
    // Track search commands (SPEC §7.5)
    TrackNext,      // Next track (TRACK SEARCH ▶▶)
    TrackPrev,      // Previous track (TRACK SEARCH ◀◀)
    // Jog mode toggle (SPEC §7.6)
    JogModeToggle,  // CDJ / Vinyl mode
    // Auto Cue (SPEC §7.8)
    AutoCueToggle,  // Toggle Auto Cue
    // Hot Cue commands
    HotCueSet,      // Set hot cue at current position
    HotCueCall,     // Jump to hot cue (play from there)
    HotCueDelete,   // Delete hot cue
    // Loop commands
    LoopIn,         // Press IN button
    LoopOut,        // Press OUT button
    LoopExit,       // Press EXIT (Reloop/Exit)
    LoopHalf,       // Halve loop length
    LoopDouble,     // Double loop length
    LoopAuto1,      // 1 beat auto loop
    LoopAuto2,      // 2 beat auto loop
    LoopAuto4,      // 4 beat auto loop
    LoopAuto8,      // 8 beat auto loop
    LoopAuto16,     // 16 beat auto loop
    LoopAuto32,     // 32 beat auto loop
    // Beat Jump commands (SPEC §7.5)
    BeatJumpFwd,    // Jump forward by current beat jump size
    BeatJumpRev,    // Jump backward by current beat jump size
    BeatJumpValueUp,   // Increase beat jump size (1->2->4->8->16->32)
    BeatJumpValueDown, // Decrease beat jump size
    // Key Shift / Master Tempo commands (SPEC §7.6)
    KeyShiftUp,     // Shift key up by 1 semitone
    KeyShiftDown,   // Shift key down by 1 semitone
    KeyShiftReset,  // Reset key shift to 0
    MasterTempoToggle, // Toggle Master Tempo (key correction on tempo change)
    // Stream metadata (set by the decode thread via the UI thread)
    SetTrackLength, // Update the real track length after the decoder opens it
    SetBeatFrames,  // Publish the analysed frames-per-beat to the deck
};

// Trivially copyable transport command for SPSC queue communication (ARC-003, ARC-010).
// Zero dynamic allocation, zero pointers.
struct DeckCommand {
    DeckCommandType type{DeckCommandType::None};
    std::uint8_t padding[3]{};
    std::int64_t timestamp_us{0};

    union {
        double seek_frame;
        int tempo_steps;
        float pitch_bend;
        struct {
            std::uint64_t total_frames;
            std::uint32_t sample_rate;
            std::uint32_t initial_cue_low;
        } load_info;
    } data{};

    static DeckCommand playPause(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::PlayPause;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand cuePress(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::CuePress;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand cueRelease(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::CueRelease;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand seek(double frame, std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::SeekFrame;
        cmd.timestamp_us = timestamp_us;
        cmd.data.seek_frame = frame;
        return cmd;
    }

    static DeckCommand tempoStep(int steps, std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::TempoStep;
        cmd.timestamp_us = timestamp_us;
        cmd.data.tempo_steps = steps;
        return cmd;
    }

    static DeckCommand tempoRangeCycle(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::TempoRangeCycle;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand tempoResetToggle(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::TempoResetToggle;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand pitchBend(float bend, std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::PitchBend;
        cmd.timestamp_us = timestamp_us;
        cmd.data.pitch_bend = bend;
        return cmd;
    }

    static DeckCommand loadTrack(std::uint64_t total_frames,
                                 std::uint32_t sample_rate,
                                 std::uint64_t initial_cue = 0,
                                 std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::LoadTrack;
        cmd.timestamp_us = timestamp_us;
        cmd.data.load_info.total_frames = total_frames;
        cmd.data.load_info.sample_rate = sample_rate;
        cmd.data.load_info.initial_cue_low = static_cast<std::uint32_t>(initial_cue);
        return cmd;
    }

    static DeckCommand unloadTrack(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::UnloadTrack;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Hot Cue commands
    // slot: 0-7 for A-H
    static DeckCommand hotCueSet(std::uint8_t slot, std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::HotCueSet;
        cmd.timestamp_us = timestamp_us;
        cmd.data.tempo_steps = static_cast<int>(slot);  // Reuse field for slot
        return cmd;
    }

    static DeckCommand hotCueCall(std::uint8_t slot, std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::HotCueCall;
        cmd.timestamp_us = timestamp_us;
        cmd.data.tempo_steps = static_cast<int>(slot);
        return cmd;
    }

    static DeckCommand hotCueDelete(std::uint8_t slot, std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::HotCueDelete;
        cmd.timestamp_us = timestamp_us;
        cmd.data.tempo_steps = static_cast<int>(slot);
        return cmd;
    }

    // Loop commands
    static DeckCommand loopIn(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::LoopIn;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand loopOut(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::LoopOut;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand loopExit(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::LoopExit;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand loopHalf(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::LoopHalf;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand loopDouble(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::LoopDouble;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand loopAuto(std::uint8_t beats, std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        // Map beat count to appropriate command type
        switch (beats) {
            case 1:  cmd.type = DeckCommandType::LoopAuto1;  break;
            case 2:  cmd.type = DeckCommandType::LoopAuto2;  break;
            case 4:  cmd.type = DeckCommandType::LoopAuto4;  break;
            case 8:  cmd.type = DeckCommandType::LoopAuto8;  break;
            case 16: cmd.type = DeckCommandType::LoopAuto16; break;
            case 32: cmd.type = DeckCommandType::LoopAuto32; break;
            default: cmd.type = DeckCommandType::LoopAuto4;  break;
        }
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Beat Jump commands
    static DeckCommand beatJumpFwd(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::BeatJumpFwd;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand beatJumpRev(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::BeatJumpRev;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand beatJumpValueUp(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::BeatJumpValueUp;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand beatJumpValueDown(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::BeatJumpValueDown;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Key Shift / Master Tempo commands
    static DeckCommand keyShiftUp(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::KeyShiftUp;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand keyShiftDown(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::KeyShiftDown;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand keyShiftReset(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::KeyShiftReset;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand masterTempoToggle(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::MasterTempoToggle;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Search/Seek commands (SPEC §7.5)
    static DeckCommand seekFwd(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::SeekFwd;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand seekRev(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::SeekRev;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand seekStop(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::SeekStop;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Track search commands (SPEC §7.5)
    static DeckCommand trackNext(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::TrackNext;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    static DeckCommand trackPrev(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::TrackPrev;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Jog mode toggle (SPEC §7.6)
    static DeckCommand jogModeToggle(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::JogModeToggle;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Auto Cue (SPEC §7.8)
    static DeckCommand autoCueToggle(std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::AutoCueToggle;
        cmd.timestamp_us = timestamp_us;
        return cmd;
    }

    // Stream metadata
    static DeckCommand setTrackLength(std::uint64_t total_frames,
                                      std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::SetTrackLength;
        cmd.timestamp_us = timestamp_us;
        cmd.data.load_info.total_frames = total_frames;
        return cmd;
    }

    static DeckCommand setBeatFrames(std::uint64_t beat_frames,
                                     std::int64_t timestamp_us = 0) noexcept {
        DeckCommand cmd;
        cmd.type = DeckCommandType::SetBeatFrames;
        cmd.timestamp_us = timestamp_us;
        cmd.data.load_info.total_frames = beat_frames;
        return cmd;
    }
};

static_assert(std::is_trivially_copyable_v<DeckCommand>,
              "DeckCommand must be trivially copyable for real-time SPSC queue");

}  // namespace djplayer::domain
