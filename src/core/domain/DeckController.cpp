#include "core/domain/DeckController.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace djplayer::domain {

DeckController::DeckController() = default;

void DeckController::processCommand(const DeckCommand& cmd) {
    switch (cmd.type) {
        case DeckCommandType::PlayPause:
            pressPlay();
            break;
        case DeckCommandType::CuePress:
            pressCue();
            break;
        case DeckCommandType::CueRelease:
            releaseCue();
            break;
        case DeckCommandType::SeekFrame:
            seekFrame(cmd.data.seek_frame);
            break;
        case DeckCommandType::TempoStep:
            stepTempo(cmd.data.tempo_steps);
            break;
        case DeckCommandType::TempoRangeCycle:
            cycleTempoRange();
            break;
        case DeckCommandType::TempoResetToggle:
            toggleTempoReset();
            break;
        case DeckCommandType::PitchBend:
            setPitchBend(cmd.data.pitch_bend);
            break;
        case DeckCommandType::LoadTrack:
            loadTrack(cmd.data.load_info.total_frames,
                      cmd.data.load_info.sample_rate,
                      cmd.data.load_info.initial_cue_low);
            break;
        case DeckCommandType::UnloadTrack:
            unloadTrack();
            break;
        // Hot Cue commands
        case DeckCommandType::HotCueSet:
            setHotCue(static_cast<std::uint8_t>(cmd.data.tempo_steps));
            break;
        case DeckCommandType::HotCueCall:
            callHotCue(static_cast<std::uint8_t>(cmd.data.tempo_steps));
            break;
        case DeckCommandType::HotCueDelete:
            deleteHotCue(static_cast<std::uint8_t>(cmd.data.tempo_steps));
            break;
        // Loop commands
        case DeckCommandType::LoopIn:
            pressLoopIn();
            break;
        case DeckCommandType::LoopOut:
            pressLoopOut();
            break;
        case DeckCommandType::LoopExit:
            pressLoopExit();
            break;
        case DeckCommandType::LoopHalf:
            halfLoop();
            break;
        case DeckCommandType::LoopDouble:
            doubleLoop();
            break;
        case DeckCommandType::LoopAuto1:
            setAutoLoop(1);
            break;
        case DeckCommandType::LoopAuto2:
            setAutoLoop(2);
            break;
        case DeckCommandType::LoopAuto4:
            setAutoLoop(4);
            break;
        case DeckCommandType::LoopAuto8:
            setAutoLoop(8);
            break;
        case DeckCommandType::LoopAuto16:
            setAutoLoop(16);
            break;
        case DeckCommandType::LoopAuto32:
            setAutoLoop(32);
            break;
        // Beat Jump commands
        case DeckCommandType::BeatJumpFwd:
            beatJumpForward();
            break;
        case DeckCommandType::BeatJumpRev:
            beatJumpReverse();
            break;
        case DeckCommandType::BeatJumpValueUp:
            beatJumpValueUp();
            break;
        case DeckCommandType::BeatJumpValueDown:
            beatJumpValueDown();
            break;
        // Key Shift / Master Tempo commands
        case DeckCommandType::KeyShiftUp:
            keyShiftUp();
            break;
        case DeckCommandType::KeyShiftDown:
            keyShiftDown();
            break;
        case DeckCommandType::KeyShiftReset:
            keyShiftReset();
            break;
        case DeckCommandType::MasterTempoToggle:
            masterTempoToggle();
            break;
        // Search/Seek commands (SPEC §7.5)
        case DeckCommandType::SeekFwd:
            seekFwd();
            break;
        case DeckCommandType::SeekRev:
            seekRev();
            break;
        case DeckCommandType::SeekStop:
            seekStop();
            break;
        // Track search commands (SPEC §7.5)
        case DeckCommandType::TrackNext:
            trackNext();
            break;
        case DeckCommandType::TrackPrev:
            trackPrev(cmd.timestamp_us);
            break;
        // Jog mode toggle (SPEC §7.6)
        case DeckCommandType::JogModeToggle:
            jogModeToggle();
            break;
        // Auto Cue (SPEC §7.8)
        case DeckCommandType::AutoCueToggle:
            autoCueToggle();
            break;
        case DeckCommandType::SetTrackLength:
            setTrackLength(cmd.data.load_info.total_frames);
            break;
        case DeckCommandType::SetBeatFrames:
            setBeatFrames(cmd.data.load_info.total_frames);
            break;
        case DeckCommandType::None:
            break;
    }
}

void DeckController::loadTrack(std::uint64_t total_frames,
                               std::uint32_t sample_rate,
                               std::uint64_t initial_cue) {
    total_frames_ = total_frames;
    sample_rate_ = sample_rate > 0 ? sample_rate : 48'000;
    cue_frame_ = std::min(initial_cue, total_frames_);
    current_frame_ = static_cast<double>(cue_frame_);
    cue_sampler_ = CueSamplerState::Inactive;
    play_state_ = PlayState::Ready;
    updateCueStatus();

    // Sync loop manager with track info
    loop_.setBeatFrames(beat_frames_);
    loop_.clear();
}

void DeckController::unloadTrack() noexcept {
    play_state_ = PlayState::Empty;
    cue_sampler_ = CueSamplerState::Inactive;
    current_frame_ = 0.0;
    total_frames_ = 0;
    cue_frame_ = 0;
    is_at_cue_ = false;
    loop_.clear();
    hot_cues_.clearAll();
}

void DeckController::setTrackLength(std::uint64_t total_frames) noexcept {
    if (total_frames == 0) {
        return;
    }
    total_frames_ = total_frames;
    if (cue_frame_ > total_frames_) {
        cue_frame_ = total_frames_;
    }
    if (current_frame_ > static_cast<double>(total_frames_)) {
        current_frame_ = static_cast<double>(total_frames_);
    }
    if (play_state_ == PlayState::StoppedAtEnd &&
        current_frame_ < static_cast<double>(total_frames_)) {
        // A previously "ended" placeholder length was too short; resume in the
        // paused state rather than silently claiming the track is over.
        play_state_ = PlayState::Paused;
    }
    updateCueStatus();
}

void DeckController::pressPlay() {
    if (play_state_ == PlayState::Empty || play_state_ == PlayState::Loading) {
        return;
    }

    if (cue_sampler_ == CueSamplerState::Pressed) {
        // Latched playback (CDJ convention, SPEC §7.7.1)
        cue_sampler_ = CueSamplerState::Latched;
        return;
    }

    if (play_state_ == PlayState::Playing) {
        play_state_ = PlayState::Paused;
    } else if (play_state_ == PlayState::StoppedAtEnd) {
        // Reached end of track in Single mode: restart from cue point (or 0) (DEK-006)
        current_frame_ = static_cast<double>(cue_frame_);
        play_state_ = PlayState::Playing;
        ++seek_serial_;
    } else {
        // Ready, Paused, or CueStandby -> Playing
        play_state_ = PlayState::Playing;
    }
    updateCueStatus();
}

void DeckController::pressCue() {
    if (play_state_ == PlayState::Empty || play_state_ == PlayState::Loading) {
        return;
    }

    if (play_state_ == PlayState::Paused) {
        // In paused state: set new cue point at current frame (SPEC §7.7.1)
        cue_frame_ = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));
        play_state_ = PlayState::CueStandby;
    } else if (play_state_ == PlayState::Playing) {
        if (cue_sampler_ == CueSamplerState::Pressed) {
            // Already holding CUE in sampler mode
            return;
        }
        // In playing state: return to cue point and stop (SPEC §7.7.1)
        current_frame_ = static_cast<double>(cue_frame_);
        play_state_ = PlayState::CueStandby;
        ++seek_serial_;
    } else if (play_state_ == PlayState::CueStandby || play_state_ == PlayState::Ready) {
        // Stopped at cue point: start Cue Point Sampler while CUE is held down
        cue_sampler_ = CueSamplerState::Pressed;
        play_state_ = PlayState::Playing;
    }
    updateCueStatus();
}

void DeckController::releaseCue() {
    if (cue_sampler_ == CueSamplerState::Latched) {
        // Latched by pressing PLAY while CUE was held: remain playing normally
        cue_sampler_ = CueSamplerState::Inactive;
    } else if (cue_sampler_ == CueSamplerState::Pressed) {
        // Sampler released without latch: return to cue point and stop
        current_frame_ = static_cast<double>(cue_frame_);
        play_state_ = PlayState::CueStandby;
        cue_sampler_ = CueSamplerState::Inactive;
        ++seek_serial_;
    }
    updateCueStatus();
}

void DeckController::seekFrame(double target_frame) {
    if (play_state_ == PlayState::Empty) {
        return;
    }

    const double clamped =
        std::clamp(target_frame, 0.0, static_cast<double>(total_frames_));
    const bool moved = std::abs(clamped - current_frame_) >= 0.5;
    current_frame_ = clamped;
    if (current_frame_ >= static_cast<double>(total_frames_) &&
        play_state_ == PlayState::Playing) {
        play_state_ = PlayState::StoppedAtEnd;
        cue_sampler_ = CueSamplerState::Inactive;
    }
    if (moved) {
        ++seek_serial_;
    }
    updateCueStatus();
}

void DeckController::advancePlayheadSilent(double delta_frames) noexcept {
    if (play_state_ == PlayState::Empty) {
        return;
    }
    current_frame_ = std::clamp(current_frame_ + delta_frames, 0.0,
                                static_cast<double>(total_frames_));
    updateCueStatus();
}

void DeckController::setPitchBend(float bend) noexcept {
    pitch_bend_ = std::clamp(bend, -1.0f, 1.0f);
}

void DeckController::setPitchBendRangePercent(double range_percent) noexcept {
    pitch_bend_range_percent_ = std::max(0.0, range_percent);
}

void DeckController::stepTempo(int steps) {
    tempo_percent_ += static_cast<double>(steps) * tempoStepSize();
    clampTempo();
}

void DeckController::cycleTempoRange() {
    switch (tempo_range_) {
        case TempoRange::Six:
            setTempoRange(TempoRange::Ten);
            break;
        case TempoRange::Ten:
            setTempoRange(TempoRange::Sixteen);
            break;
        case TempoRange::Sixteen:
            setTempoRange(TempoRange::Wide);
            break;
        case TempoRange::Wide:
            setTempoRange(TempoRange::Six);
            break;
    }
}

void DeckController::setTempoRange(TempoRange range) {
    tempo_range_ = range;
    clampTempo();
}

void DeckController::setTempoPercent(double percent) {
    tempo_percent_ = percent;
    clampTempo();
}

void DeckController::toggleTempoReset() noexcept {
    tempo_reset_ = !tempo_reset_;
}

void DeckController::setTempoReset(bool active) noexcept {
    tempo_reset_ = active;
}

double DeckController::tempoStepSize() const noexcept {
    switch (tempo_range_) {
        case TempoRange::Six:
            return 0.02;   // 0.02% (SPEC §7.3.1)
        case TempoRange::Ten:
            return 0.05;   // 0.05%
        case TempoRange::Sixteen:
            return 0.05;   // 0.05%
        case TempoRange::Wide:
            return 0.50;   // 0.50%
    }
    return 0.02;
}

double DeckController::tempoLimitPercent() const noexcept {
    switch (tempo_range_) {
        case TempoRange::Six:
            return 6.0;
        case TempoRange::Ten:
            return 10.0;
        case TempoRange::Sixteen:
            return 16.0;
        case TempoRange::Wide:
            return 100.0;
    }
    return 6.0;
}

void DeckController::clampTempo() {
    const double limit = tempoLimitPercent();
    tempo_percent_ = std::clamp(tempo_percent_, -limit, limit);
}

double DeckController::effectivePlaybackRate() const noexcept {
    double base_rate = 1.0;
    if (!tempo_reset_) {
        base_rate = 1.0 + (tempo_percent_ / 100.0);
        if (base_rate < 0.0) {
            base_rate = 0.0;  // WIDE -100% halts playback (TMP-002)
        }
    }

    const double bend_factor =
        1.0 + (static_cast<double>(pitch_bend_) * (pitch_bend_range_percent_ / 100.0));
    const double effective = base_rate * std::max(0.0, bend_factor);

    // Apply search/seek multiplier (SPEC §7.5: SEARCH ◀◀/▶▶ accelerates)
    if (seek_fwd_active_) {
        return effective * seek_speed_multiplier_;
    }
    if (seek_rev_active_) {
        return -effective * seek_speed_multiplier_;  // Negative = rewind
    }

    return effective;
}

double DeckController::advanceFrames(double nominal_frames) {
    if (play_state_ != PlayState::Playing || nominal_frames <= 0.0) {
        return 0.0;
    }

    const double rate = effectivePlaybackRate();
    const double delta = nominal_frames * rate;
    current_frame_ += delta;

    // Loop playback: wrap at the OUT point back to the IN point. The audio
    // engine notices the bumped seek serial and re-aligns the decoder stream.
    const bool loop_active = loop_.state() == LoopState::Active;
    const double loop_in = static_cast<double>(loop_.inPoint().frame);
    const double loop_out = static_cast<double>(loop_.outPoint().frame);
    if (loop_active && loop_.inPoint().valid && loop_.outPoint().valid &&
        loop_out > loop_in && current_frame_ >= loop_out) {
        const double length = loop_out - loop_in;
        const double overflow = std::fmod(current_frame_ - loop_in, length);
        current_frame_ = loop_in + std::max(0.0, overflow);
        ++seek_serial_;
    } else if (current_frame_ >= static_cast<double>(total_frames_)) {
        current_frame_ = static_cast<double>(total_frames_);
        play_state_ = PlayState::StoppedAtEnd;
        cue_sampler_ = CueSamplerState::Inactive;
    }

    updateCueStatus();
    return delta;
}

bool DeckController::isPlaying() const noexcept {
    return play_state_ == PlayState::Playing;
}

bool DeckController::isPaused() const noexcept {
    return play_state_ == PlayState::Paused;
}

bool DeckController::isAtCue() const noexcept {
    return is_at_cue_;
}

void DeckController::updateCueStatus() noexcept {
    // True when stopped or at cue point within a tight tolerance (< 1 frame)
    is_at_cue_ = (total_frames_ > 0) &&
                 (std::abs(current_frame_ - static_cast<double>(cue_frame_)) < 0.5);
}

DeckStateSnapshot DeckController::snapshot() const noexcept {
    DeckStateSnapshot snap;
    snap.play_state = play_state_;
    snap.cue_sampler = cue_sampler_;
    snap.tempo_range = tempo_range_;
    snap.current_frame = current_frame_;
    snap.total_frames = total_frames_;
    snap.cue_frame = cue_frame_;
    snap.sample_rate = sample_rate_;
    snap.tempo_percent = tempo_percent_;
    snap.effective_rate = effectivePlaybackRate();
    snap.pitch_bend = pitch_bend_;
    snap.tempo_reset = tempo_reset_;
    snap.is_at_cue = is_at_cue_;

    // Beat grid
    snap.beat_frames = beat_frames_;
    snap.bpm = beat_frames_ > 0 ? 60.0 * sample_rate_ / beat_frames_ : 120.0;

    // Hot Cues
    for (std::size_t i = 0; i < 8; ++i) {
        const auto& cue = hot_cues_.allCues()[i];
        snap.hot_cues[i].frame = cue.frame;
        snap.hot_cues[i].color = cue.color;
        snap.hot_cues[i].valid = cue.valid;
    }

    // Loop
    snap.loop.state = static_cast<DeckStateSnapshot::LoopSnapshot::State>(loop_.state());
    snap.loop.mode = static_cast<DeckStateSnapshot::LoopSnapshot::Mode>(loop_.mode());
    snap.loop.in_frame = loop_.inPoint().frame;
    snap.loop.out_frame = loop_.outPoint().frame;
    snap.loop.in_valid = loop_.inPoint().valid;
    snap.loop.out_valid = loop_.outPoint().valid;

    // Beat Jump
    snap.beat_jump_size = beat_jump_size_;

    // Key Shift / Master Tempo
    snap.key_shift_semitones = key_shift_semitones_;
    snap.master_tempo_enabled = master_tempo_enabled_;

    return snap;
}

// Hot Cue implementation

void DeckController::setHotCue(std::uint8_t slot) {
    if (slot >= HotCueManager::kNumSlots) return;
    if (total_frames_ == 0) return;

    const std::uint64_t current_frame = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));
    const std::uint64_t quantized_frame = HotCueManager::quantizeToBeat(current_frame, beat_frames_);

    // Assign colors for each slot (CDJ convention: A=Red, B=Orange, C=Yellow, D=Green, E=Blue, F=Purple, G=Pink, H=White)
    static constexpr std::uint32_t kSlotColors[HotCueManager::kNumSlots] = {
        0xFFFF0000,  // A - Red
        0xFFFF8000,  // B - Orange
        0xFFFFFF00,  // C - Yellow
        0xFF00FF00,  // D - Green
        0xFF0000FF,  // E - Blue
        0xFF8000FF,  // F - Purple
        0xFFFF00FF,  // G - Pink
        0xFFFFFFFF,  // H - White
    };

    hot_cues_.setCue(static_cast<HotCueSlot>(slot), quantized_frame, kSlotColors[slot]);
}

void DeckController::callHotCue(std::uint8_t slot) {
    if (slot >= HotCueManager::kNumSlots) return;
    if (total_frames_ == 0) return;

    const std::uint64_t current_frame = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));
    const std::uint64_t target_frame = hot_cues_.callCue(static_cast<HotCueSlot>(slot), current_frame);

    if (target_frame != current_frame && hot_cues_.hasCue(static_cast<HotCueSlot>(slot))) {
        seekFrame(static_cast<double>(target_frame));
        // If we were playing, continue playing from the new position
        // If we were stopped/paused, go to CueStandby at the hot cue point
        if (play_state_ != PlayState::Playing) {
            cue_frame_ = target_frame;
            play_state_ = PlayState::CueStandby;
            updateCueStatus();
        }
    }
}

void DeckController::deleteHotCue(std::uint8_t slot) {
    if (slot >= HotCueManager::kNumSlots) return;
    hot_cues_.deleteCue(static_cast<HotCueSlot>(slot));
}

void DeckController::clearAllHotCues() noexcept {
    hot_cues_.clearAll();
}

// Loop implementation

void DeckController::pressLoopIn() {
    if (total_frames_ == 0) return;

    const std::uint64_t current_frame = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));

    if (loop_.state() == LoopState::Active) {
        // Move IN point to current position
        loop_.pressIn();
        // Set new IN point at current position
        if (loop_.mode() == LoopMode::Manual) {
            loop_.pressOut();
            loop_.setManualLoop(current_frame, loop_.outPoint().frame);
        }
    } else if (beat_frames_ > 0 && loop_.state() == LoopState::Inactive) {
        // Auto loop from current position
        loop_.pressIn();
        loop_.pressOut();
        const std::uint64_t loop_length = beat_frames_ * loop_.beatFrames();  // auto_loop_beats_ * beat_frames
        loop_.setManualLoop(current_frame, current_frame + loop_length);
    } else {
        // Manual IN - wait for OUT
        loop_.pressIn();
        // IN point will be set when OUT is pressed
    }
}

void DeckController::pressLoopOut() {
    if (total_frames_ == 0) return;

    const std::uint64_t current_frame = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));

    if (loop_.state() == LoopState::WaitingIn) {
        // Complete manual loop
        loop_.pressOut();
        const std::uint64_t in_frame = loop_.inPoint().frame;
        loop_.setManualLoop(in_frame, current_frame);
    } else if (beat_frames_ > 0 && loop_.state() == LoopState::Inactive) {
        // Auto loop ending at current position
        loop_.pressIn();
        loop_.pressOut();
        const std::uint64_t loop_length = beat_frames_ * loop_.beatFrames();
        loop_.setManualLoop(current_frame - loop_length, current_frame);
    }
}

void DeckController::pressLoopExit() {
    loop_.pressExit();
}

void DeckController::halfLoop() {
    loop_.halfLoop();
}

void DeckController::doubleLoop() {
    loop_.doubleLoop();
}

void DeckController::setAutoLoop(std::uint8_t beats) {
    loop_.setAutoLoop(beats);
    if (beat_frames_ > 0 && total_frames_ > 0) {
        const std::uint64_t current_frame = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));
        const std::uint64_t loop_length = beat_frames_ * beats;
        loop_.setManualLoop(current_frame, current_frame + loop_length);
    }
}

void DeckController::clearLoop() noexcept {
    loop_.clear();
}

LoopState DeckController::loopState() const noexcept {
    return loop_.state();
}

bool DeckController::isLoopActive() const noexcept {
    return loop_.state() == LoopState::Active;
}

// Beat Jump implementation

void DeckController::beatJumpForward() {
    if (total_frames_ == 0 || beat_frames_ == 0) return;

    const std::uint64_t current_frame = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));
    const std::uint64_t jump_frames = beat_frames_ * beat_jump_size_;
    std::uint64_t target_frame = current_frame + jump_frames;

    // Clamp to track end
    if (target_frame >= total_frames_) {
        target_frame = total_frames_ > 0 ? total_frames_ - 1 : 0;
    }

    seekFrame(static_cast<double>(target_frame));
}

void DeckController::beatJumpReverse() {
    if (total_frames_ == 0 || beat_frames_ == 0) return;

    const std::uint64_t current_frame = static_cast<std::uint64_t>(std::max(0.0, std::round(current_frame_)));
    const std::uint64_t jump_frames = beat_frames_ * beat_jump_size_;

    std::uint64_t target_frame;
    if (current_frame <= jump_frames) {
        target_frame = 0;
    } else {
        target_frame = current_frame - jump_frames;
    }

    seekFrame(static_cast<double>(target_frame));
}

void DeckController::beatJumpValueUp() {
    // Cycle through: 1, 2, 4, 8, 16, 32
    static constexpr std::uint8_t kSizes[] = {1, 2, 4, 8, 16, 32};
    for (std::size_t i = 0; i < sizeof(kSizes); ++i) {
        if (beat_jump_size_ < kSizes[i]) {
            beat_jump_size_ = kSizes[i];
            return;
        }
    }
    // Already at max, wrap to min
    beat_jump_size_ = kSizes[0];
}

void DeckController::beatJumpValueDown() {
    // Cycle through: 1, 2, 4, 8, 16, 32 (reverse)
    static constexpr std::uint8_t kSizes[] = {1, 2, 4, 8, 16, 32};
    for (std::size_t i = 0; i < sizeof(kSizes); ++i) {
        if (beat_jump_size_ <= kSizes[i]) {
            if (i > 0) {
                beat_jump_size_ = kSizes[i - 1];
            } else {
                // Already at min, wrap to max
                beat_jump_size_ = kSizes[sizeof(kSizes) - 1];
            }
            return;
        }
    }
}

// Key Shift / Master Tempo implementation

void DeckController::keyShiftUp() {
    if (key_shift_semitones_ < 7) {
        ++key_shift_semitones_;
    }
}

void DeckController::keyShiftDown() {
    if (key_shift_semitones_ > -7) {
        --key_shift_semitones_;
    }
}

void DeckController::keyShiftReset() {
    key_shift_semitones_ = 0;
}

void DeckController::masterTempoToggle() {
    master_tempo_enabled_ = !master_tempo_enabled_;
}

// Search/Seek implementation (SPEC §7.5)
void DeckController::seekFwd() {
    if (play_state_ == PlayState::Empty) return;
    seek_fwd_active_ = true;
    seek_rev_active_ = false;
    seek_speed_multiplier_ = 2.0;  // Start at 2x, will accelerate
}

void DeckController::seekRev() {
    if (play_state_ == PlayState::Empty) return;
    seek_rev_active_ = true;
    seek_fwd_active_ = false;
    seek_speed_multiplier_ = 2.0;  // Start at 2x, will accelerate
}

void DeckController::seekStop() {
    const bool was_seeking = seek_fwd_active_ || seek_rev_active_;
    seek_fwd_active_ = false;
    seek_rev_active_ = false;
    seek_speed_multiplier_ = 1.0;
    if (was_seeking) {
        // The decoder stream is still wherever search started; re-align it to
        // the position the playhead reached while searching.
        ++seek_serial_;
    }
}

// Call from audio thread to accelerate search speed (SPEC: 1s→2s→4s... max 32x)
void DeckController::updateSeekSpeed(double dt_seconds) {
    if (seek_fwd_active_ || seek_rev_active_) {
        seek_speed_multiplier_ = std::min(seek_speed_multiplier_ * (1.0 + dt_seconds * 2.0), 32.0);
    }
}

// Track search implementation (SPEC §7.5)
void DeckController::trackNext() {
    if (track_change_cb_) {
        track_change_cb_(true);  // true = next
    }
}

void DeckController::trackPrev(int64_t timestamp_us) {
    // Double-press within 500ms = previous track (SPEC §7.5)
    bool is_double_press = (timestamp_us - last_track_prev_press_us_) < 500'000;
    last_track_prev_press_us_ = timestamp_us;

    if (track_change_cb_) {
        track_change_cb_(is_double_press);  // true = next (but double-press means prev), false = current track to start
    }
}

// Jog mode toggle (SPEC §7.6)
void DeckController::jogModeToggle() {
    jog_mode_ = !jog_mode_;
}

// Auto Cue (SPEC §7.8)
void DeckController::autoCueToggle() {
    auto_cue_enabled_ = !auto_cue_enabled_;
}

void DeckController::setKeyShiftSemitones(int8_t semitones) noexcept {
    key_shift_semitones_ = std::clamp(semitones, int8_t(-7), int8_t(7));
}

void DeckController::setMasterTempoEnabled(bool enabled) noexcept {
    master_tempo_enabled_ = enabled;
}

}  // namespace djplayer::domain
