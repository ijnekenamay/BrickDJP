#include "core/domain/Loop.h"

#include <algorithm>

namespace djplayer::domain {

constexpr std::uint8_t LoopManager::kAutoLoopBeats[];

void LoopManager::pressIn() noexcept {
    if (state_ == LoopState::Active) {
        // Already in loop: move IN point to current position (if playing)
        // This would need current position passed in
        return;
    }

    if (state_ == LoopState::Inactive && beat_frames_ > 0 && quantize_enabled_) {
        // Set auto loop from current position
        // Note: actual frame would be set by caller with current position
        mode_ = LoopMode::Auto;
        state_ = LoopState::Active;
        // out_point will be set by caller based on auto_loop_beats_
    } else {
        // Manual IN
        mode_ = LoopMode::Manual;
        state_ = LoopState::WaitingIn;
        // in_point will be set by caller
    }
}

void LoopManager::pressOut() noexcept {
    if (state_ == LoopState::WaitingIn && in_point_.valid) {
        // Complete manual loop
        state_ = LoopState::Active;
        mode_ = LoopMode::Manual;
    } else if (state_ == LoopState::Inactive && beat_frames_ > 0 && quantize_enabled_) {
        // Set auto loop ending at current position
        mode_ = LoopMode::Auto;
        state_ = LoopState::Active;
        // in_point will be set by caller based on auto_loop_beats_
    }
}

bool LoopManager::pressExit() noexcept {
    if (state_ == LoopState::Active) {
        // Exit loop
        state_ = LoopState::Inactive;
        return true;
    } else if (state_ == LoopState::WaitingIn) {
        // Cancel waiting IN
        state_ = LoopState::Inactive;
        in_point_.clear();
        return true;
    } else if (state_ == LoopState::Inactive && in_point_.valid && out_point_.valid) {
        // Reloop - reactivate previous loop
        state_ = LoopState::Active;
        return true;
    }
    return false;
}

void LoopManager::halfLoop() noexcept {
    if (state_ != LoopState::Active || !in_point_.valid || !out_point_.valid) return;

    const std::uint64_t length = out_point_.frame - in_point_.frame;
    if (length <= beat_frames_) return;  // Don't go below 1 beat

    // Halve the loop, keeping IN point
    out_point_.frame = in_point_.frame + length / 2;
}

void LoopManager::doubleLoop() noexcept {
    if (state_ != LoopState::Active || !in_point_.valid || !out_point_.valid) return;

    const std::uint64_t length = out_point_.frame - in_point_.frame;
    // Double the loop, keeping IN point
    out_point_.frame = in_point_.frame + length * 2;
}

void LoopManager::setAutoLoop(std::uint8_t beats) noexcept {
    auto_loop_beats_ = beats;
    if (beat_frames_ > 0) {
        mode_ = LoopMode::Auto;
        state_ = LoopState::Active;
        // Actual frames will be set by caller
    }
}

bool LoopManager::isInLoop(std::uint64_t frame) const noexcept {
    if (state_ != LoopState::Active || !in_point_.valid || !out_point_.valid) {
        return false;
    }
    return frame >= in_point_.frame && frame < out_point_.frame;
}

std::uint64_t LoopManager::loopLengthFrames() const noexcept {
    if (!in_point_.valid || !out_point_.valid) return 0;
    if (out_point_.frame <= in_point_.frame) return 0;
    return out_point_.frame - in_point_.frame;
}

std::uint64_t LoopManager::quantizeToBeat(std::uint64_t frame) const noexcept {
    if (beat_frames_ == 0) return frame;
    // Round to nearest beat
    return ((frame + beat_frames_ / 2) / beat_frames_) * beat_frames_;
}

void LoopManager::clear() noexcept {
    state_ = LoopState::Inactive;
    mode_ = LoopMode::Manual;
    in_point_.clear();
    out_point_.clear();
}

void LoopManager::setManualLoop(std::uint64_t in_frame, std::uint64_t out_frame) noexcept {
    in_point_.frame = quantizeToBeat(in_frame);
    in_point_.valid = true;
    out_point_.frame = quantizeToBeat(out_frame);
    out_point_.valid = true;
    state_ = LoopState::Active;
    mode_ = LoopMode::Manual;
}

}  // namespace djplayer::domain