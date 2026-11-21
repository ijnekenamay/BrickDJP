#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace djplayer::domain {

// Loop system (SPEC §7.4, §10.1)
// Supports auto loops (beat-aligned) and manual loops
// Quantized to beat grid when beat grid is available

enum class LoopState : std::uint8_t {
    Inactive = 0,
    WaitingIn,      // IN pressed, waiting for OUT (manual loop)
    Active,         // Loop is active (playing within loop region)
    ExitPending,    // EXIT pressed, will exit at loop end
};

enum class LoopMode : std::uint8_t {
    Manual = 0,     // Manual IN/OUT points
    Auto,           // Auto loop (beat-aligned, power-of-2 beats)
};

struct LoopPoint {
    std::uint64_t frame{0};   // Frame position at engine sample rate
    bool valid{false};

    void clear() noexcept { frame = 0; valid = false; }
};

class LoopManager {
public:
    LoopManager() = default;
    ~LoopManager() = default;

    LoopManager(const LoopManager&) = default;
    LoopManager& operator=(const LoopManager&) = default;

    // Set beat grid (frames per beat at engine sample rate)
    void setBeatFrames(std::uint64_t beat_frames) noexcept { beat_frames_ = beat_frames; }
    [[nodiscard]] std::uint64_t beatFrames() const noexcept { return beat_frames_; }

    // Auto loop sizes (in beats)
    static constexpr std::uint8_t kAutoLoopBeats[] = {1, 2, 4, 8, 16, 32};
    static constexpr std::size_t kNumAutoLoops = 6;

    // State query (inline so LoopState is visible)
    [[nodiscard]] LoopState state() const noexcept { return state_; }
    [[nodiscard]] LoopMode mode() const noexcept { return mode_; }

    // Press IN button - start manual loop or set auto loop
    // If beat_frames > 0 and no loop active, sets auto loop of given beat count
    // Otherwise starts manual IN point
    void pressIn() noexcept;

    // Press OUT button - complete manual loop or set auto loop end
    void pressOut() noexcept;

    // Press EXIT (Reloop/Exit) - exit loop or reloop if inactive
    // Returns true if loop state changed
    bool pressExit() noexcept;

    // Loop half - halve the loop length (maintains start point)
    void halfLoop() noexcept;

    // Loop double - double the loop length (maintains start point)
    void doubleLoop() noexcept;

    // Set loop to specific beat count (1, 2, 4, 8, 16, 32)
    void setAutoLoop(std::uint8_t beats) noexcept;

    // Get loop points
    [[nodiscard]] const LoopPoint& inPoint() const noexcept { return in_point_; }
    [[nodiscard]] const LoopPoint& outPoint() const noexcept { return out_point_; }

    // Check if position is within loop region
    [[nodiscard]] bool isInLoop(std::uint64_t frame) const noexcept;

    // Get loop length in frames
    [[nodiscard]] std::uint64_t loopLengthFrames() const noexcept;

    // Quantize frame to beat grid
    [[nodiscard]] std::uint64_t quantizeToBeat(std::uint64_t frame) const noexcept;

    // Clear loop (on track change)
    void clear() noexcept;

    // Set loop points directly (for manual loop)
    void setManualLoop(std::uint64_t in_frame, std::uint64_t out_frame) noexcept;

private:
    LoopState state_{LoopState::Inactive};
    LoopMode mode_{LoopMode::Manual};
    LoopPoint in_point_;
    LoopPoint out_point_;
    std::uint64_t beat_frames_{0};  // Frames per beat at engine sample rate
    std::uint8_t auto_loop_beats_{4};  // Default 4 beats
    bool quantize_enabled_{true};
};

}  // namespace djplayer::domain