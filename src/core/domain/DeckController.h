#pragma once

#include "core/domain/DeckCommand.h"
#include "core/domain/DeckState.h"
#include "core/domain/HotCue.h"
#include "core/domain/Loop.h"

#include <cstdint>

namespace djplayer::domain {

class DeckController {
public:
    DeckController();
    ~DeckController() = default;

    // Dispatches a trivially copyable DeckCommand from SPSC queue
    void processCommand(const DeckCommand& cmd);

    // Track lifecycle
    void loadTrack(std::uint64_t total_frames,
                   std::uint32_t sample_rate = 48'000,
                   std::uint64_t initial_cue = 0);
    void unloadTrack() noexcept;

    // Transport controls (SPEC §7.2, §7.7)
    void pressPlay();
    void pressCue();
    void releaseCue();

    // Direct seek / position update
    void seekFrame(double target_frame);

    // Jog / pitch bend control (SPEC §7.6)
    // bend: -1.0f (max down) to +1.0f (max up)
    void setPitchBend(float bend) noexcept;
    void setPitchBendRangePercent(double range_percent) noexcept;

    // Tempo controls (SPEC §7.3)
    void stepTempo(int steps);
    void cycleTempoRange();
    void setTempoRange(TempoRange range);
    void setTempoPercent(double percent);
    void toggleTempoReset() noexcept;
    void setTempoReset(bool active) noexcept;

    // Hot Cue controls (SPEC §7.2, §10.1)
    // 8 slots (A-H), quantized to beat grid when beat grid is available
    void setHotCue(std::uint8_t slot);
    void callHotCue(std::uint8_t slot);
    void deleteHotCue(std::uint8_t slot);
    void clearAllHotCues() noexcept;

    // Beat grid for quantization (set by analysis)
    void setBeatFrames(std::uint64_t beat_frames) noexcept { beat_frames_ = beat_frames; }
    [[nodiscard]] std::uint64_t beatFrames() const noexcept { return beat_frames_; }

    [[nodiscard]] const HotCueManager& hotCues() const noexcept { return hot_cues_; }

    // Loop controls (SPEC §7.4, §10.1)
    void pressLoopIn();
    void pressLoopOut();
    void pressLoopExit();
    void halfLoop();
    void doubleLoop();
    void setAutoLoop(std::uint8_t beats);
    void clearLoop() noexcept;

    [[nodiscard]] const LoopManager& loop() const noexcept { return loop_; }
    [[nodiscard]] LoopState loopState() const noexcept;
    [[nodiscard]] bool isLoopActive() const noexcept;

    // Beat Jump controls (SPEC §7.5, §10.1)
    // Beat-aligned jumps: 1, 2, 4, 8, 16, 32 beats
    void beatJumpForward();
    void beatJumpReverse();
    void beatJumpValueUp();
    void beatJumpValueDown();

    [[nodiscard]] std::uint8_t beatJumpSize() const noexcept { return beat_jump_size_; }
    void setBeatJumpSize(std::uint8_t size) noexcept { beat_jump_size_ = size; }

    // Key Shift / Master Tempo controls (SPEC §7.6, §10.1)
    // Key Shift: ±7 semitones, Master Tempo: pitch correction on tempo change
    void keyShiftUp();
    void keyShiftDown();
    void keyShiftReset();
    void masterTempoToggle();

    [[nodiscard]] int8_t keyShiftSemitones() const noexcept { return key_shift_semitones_; }
    [[nodiscard]] bool masterTempoEnabled() const noexcept { return master_tempo_enabled_; }
    void setKeyShiftSemitones(int8_t semitones) noexcept;
    void setMasterTempoEnabled(bool enabled) noexcept;

    // Playback progress (called by audio renderer or test harness)
    // advances current frame by (nominal_frames * effectiveRate())
    // Returns actual frames advanced.
    double advanceFrames(double nominal_frames);

    // Queries
    [[nodiscard]] PlayState playState() const noexcept { return play_state_; }
    [[nodiscard]] bool isPlaying() const noexcept;
    [[nodiscard]] bool isPaused() const noexcept;
    [[nodiscard]] bool isAtCue() const noexcept;
    [[nodiscard]] double currentFrame() const noexcept { return current_frame_; }
    [[nodiscard]] std::uint64_t totalFrames() const noexcept { return total_frames_; }
    [[nodiscard]] std::uint64_t cueFrame() const noexcept { return cue_frame_; }
    [[nodiscard]] TempoRange tempoRange() const noexcept { return tempo_range_; }
    [[nodiscard]] double tempoPercent() const noexcept { return tempo_percent_; }
    [[nodiscard]] bool isTempoReset() const noexcept { return tempo_reset_; }
    [[nodiscard]] double effectivePlaybackRate() const noexcept;
    [[nodiscard]] DeckStateSnapshot snapshot() const noexcept;

    // Helper: returns step size for the current tempo range
    [[nodiscard]] double tempoStepSize() const noexcept;

    // Helper: returns max percent limit for current range
    [[nodiscard]] double tempoLimitPercent() const noexcept;

private:
    void clampTempo();
    void updateCueStatus() noexcept;

    PlayState play_state_{PlayState::Empty};
    CueSamplerState cue_sampler_{CueSamplerState::Inactive};
    TempoRange tempo_range_{TempoRange::Six};

    double current_frame_{0.0};
    std::uint64_t total_frames_{0};
    std::uint64_t cue_frame_{0};
    std::uint32_t sample_rate_{48'000};

    double tempo_percent_{0.0};
    bool tempo_reset_{false};
    float pitch_bend_{0.0f};
    double pitch_bend_range_percent_{8.0};  // Default +/- 8% (SPEC §7.6.2)
    bool is_at_cue_{false};

    // Hot Cue manager
    HotCueManager hot_cues_{};
    std::uint64_t beat_frames_{0};  // Frames per beat at engine sample rate (48kHz)

    // Loop manager
    LoopManager loop_{};

    // Beat Jump
    std::uint8_t beat_jump_size_{4};  // Default 4 beats (1, 2, 4, 8, 16, 32)

    // Key Shift / Master Tempo
    int8_t key_shift_semitones_{0};       // Range: -7 to +7
    bool master_tempo_enabled_{true};     // Default ON (SPEC §7.6.1)
};

}  // namespace djplayer::domain
