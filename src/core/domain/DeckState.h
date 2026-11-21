#pragma once

#include <cstdint>
#include <string>

namespace djplayer::domain {

// Deck playback states according to DJPLAYER_SPEC §7.1.
enum class PlayState {
    Empty,          // No track loaded
    Loading,        // Track file is loading or prebuffering
    Ready,          // Loaded and stopped at initial cue / 0, ready to play
    Playing,        // Playing
    Paused,         // Paused at current frame
    CueStandby,     // Stopped at active cue point (Cue LED lit)
    StoppedAtEnd,   // Reached end of track in Single mode
    Error,          // Loading or decoding error
};

// State of the Cue Point Sampler (manual p.52, SPEC §7.7.1).
enum class CueSamplerState {
    Inactive,
    Pressed,        // CUE held down; temporary playback while pressed
    Latched,        // PLAY was pressed while CUE held down; latched to normal playback
};

enum class TempoRange {
    Six,        // +/- 6%,  step: 0.02%
    Ten,        // +/- 10%, step: 0.05%
    Sixteen,    // +/- 16%, step: 0.05%
    Wide,       // +/- 100%, step: 0.5%
};

inline const char* toString(PlayState state) noexcept {
    switch (state) {
        case PlayState::Empty:
            return "EMPTY";
        case PlayState::Loading:
            return "LOADING";
        case PlayState::Ready:
            return "READY";
        case PlayState::Playing:
            return "PLAYING";
        case PlayState::Paused:
            return "PAUSED";
        case PlayState::CueStandby:
            return "CUE_STANDBY";
        case PlayState::StoppedAtEnd:
            return "STOPPED_AT_END";
        case PlayState::Error:
            return "ERROR";
    }
    return "?";
}

inline const char* toString(TempoRange range) noexcept {
    switch (range) {
        case TempoRange::Six:
            return "+/-6%";
        case TempoRange::Ten:
            return "+/-10%";
        case TempoRange::Sixteen:
            return "+/-16%";
        case TempoRange::Wide:
            return "WIDE";
    }
    return "?";
}

// Compact snapshot of current deck state for UI and telemetry.
struct DeckStateSnapshot {
    PlayState play_state{PlayState::Empty};
    CueSamplerState cue_sampler{CueSamplerState::Inactive};
    TempoRange tempo_range{TempoRange::Six};

    double current_frame{0.0};
    std::uint64_t total_frames{0};
    std::uint64_t cue_frame{0};
    std::uint32_t sample_rate{48'000};

    double tempo_percent{0.0};       // Slider position in percent (e.g. +1.5%)
    double effective_rate{1.0};       // Effective playback speed ratio (r = 1 + p/100 * bend)
    float pitch_bend{0.0f};          // Current jog pitch bend (-1.0f .. +1.0f)
    bool tempo_reset{false};         // True when TEMPO RESET is active
    bool is_at_cue{false};           // True when playback position is at cue_frame

    // Beat grid for quantization (SPEC §7.2, §7.4, §7.5)
    std::uint64_t beat_frames{0};         // Frames per beat at engine sample rate
    double bpm{120.0};                    // Track BPM

    // Hot Cues (8 slots A-H)
    struct HotCueSnapshot {
        std::uint64_t frame{0};
        std::uint32_t color{0xFFFFFFFF};
        bool valid{false};
    };
    HotCueSnapshot hot_cues[8] = {};

    // Loop state (SPEC §7.4)
    struct LoopSnapshot {
        enum class State : std::uint8_t { Inactive = 0, WaitingIn, Active, ExitPending };
        enum class Mode : std::uint8_t { Manual = 0, Auto };
        State state{State::Inactive};
        Mode mode{Mode::Manual};
        std::uint64_t in_frame{0};
        std::uint64_t out_frame{0};
        bool in_valid{false};
        bool out_valid{false};
    };
    LoopSnapshot loop{};

    // Beat Jump size (1, 2, 4, 8, 16, 32 beats)
    std::uint8_t beat_jump_size{4};

    // Key Shift / Master Tempo
    int8_t key_shift_semitones{0};
    bool master_tempo_enabled{true};

    // Time calculations
    [[nodiscard]] double elapsedSeconds() const noexcept {
        return sample_rate > 0 ? current_frame / sample_rate : 0.0;
    }

    [[nodiscard]] double totalSeconds() const noexcept {
        return sample_rate > 0 ? static_cast<double>(total_frames) / sample_rate : 0.0;
    }

    [[nodiscard]] double remainSeconds() const noexcept {
        const double total = totalSeconds();
        const double elapsed = elapsedSeconds();
        return total > elapsed ? total - elapsed : 0.0;
    }
};

}  // namespace djplayer::domain
