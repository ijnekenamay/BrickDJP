#pragma once

#include "core/domain/DeckCommand.h"
#include "core/domain/DeckState.h"
#include "core/domain/HotCue.h"
#include "core/domain/Loop.h"

#include <cstdint>
#include <functional>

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

    // Update the real track length once the decoder has opened the file.
    // Unlike loadTrack() this never resets the transport position or state.
    void setTrackLength(std::uint64_t total_frames) noexcept;

    // Transport controls (SPEC §7.2, §7.7)
    void pressPlay();
    void pressCue();
    void releaseCue();

    // Direct seek / position update
    void seekFrame(double target_frame);

    // Move the playhead without flagging a discontinuity (used by the audio
    // engine for reverse search, where the decoder catches up on release).
    void advancePlayheadSilent(double delta_frames) noexcept;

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
    void setBeatFrames(std::uint64_t beat_frames) noexcept {
        beat_frames_ = beat_frames;
        loop_.setBeatFrames(beat_frames);
    }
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

    // Search/Seek commands (SPEC §7.5) - continuous seek while held
    void seekFwd();
    void seekRev();
    void seekStop();
    void updateSeekSpeed(double dt_seconds);  // Accelerate search speed
    [[nodiscard]] bool isSeeking() const noexcept {
        return seek_fwd_active_ || seek_rev_active_;
    }

    // Track search commands (SPEC §7.5) - requires callback to load next/prev track
    using TrackChangeCallback = std::function<void(bool next)>;
    void setTrackChangeCallback(TrackChangeCallback cb) noexcept { track_change_cb_ = std::move(cb); }
    void trackNext();
    void trackPrev(int64_t timestamp_us = 0);  // Double-press within 500ms = previous track

    // Jog mode toggle (SPEC §7.6) - CDJ / Vinyl mode
    void jogModeToggle();
    [[nodiscard]] bool jogMode() const noexcept { return jog_mode_; }

    // Auto Cue (SPEC §7.8)
    void autoCueToggle();
    [[nodiscard]] bool autoCueEnabled() const noexcept { return auto_cue_enabled_; }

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

    // Monotonic counter bumped on every playhead discontinuity (seek, cue
    // return, hot cue call, beat jump, loop wrap). The audio engine watches
    // this and asks the decoder to re-align its stream.
    [[nodiscard]] std::uint32_t seekSerial() const noexcept { return seek_serial_; }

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

    // Search/Seek state
    bool seek_fwd_active_{false};
    bool seek_rev_active_{false};
    double seek_speed_multiplier_{1.0};  // 1.0 = normal, >1 = fast forward, <0 = rewind
    std::uint32_t seek_serial_{0};       // Bumped on playhead discontinuities

    // Jog mode (CDJ / Vinyl)
    bool jog_mode_{false};                // false = CDJ, true = Vinyl

    // Auto Cue
    bool auto_cue_enabled_{true};         // Default ON (SPEC §7.8)

    // Track change callback (for TrackNext/TrackPrev)
    TrackChangeCallback track_change_cb_;
    int64_t last_track_prev_press_us_{0};  // For double-press detection
};

}  // namespace djplayer::domain
