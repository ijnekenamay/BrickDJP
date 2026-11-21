#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace djplayer::domain {

// Hot Cue system (SPEC §7.2, §10.1)
// 8 slots (A-H) per track, quantized to beat grid

enum class HotCueSlot : std::uint8_t {
    A = 0, B, C, D, E, F, G, H,
    Count
};

struct HotCuePoint {
    std::uint64_t frame{0};           // Frame position in track (at engine sample rate)
    std::uint32_t color{0xFFFFFFFF};  // RGBA color for UI
    bool valid{false};

    [[nodiscard]] bool isValid() const noexcept { return valid; }
    void clear() noexcept { frame = 0; color = 0xFFFFFFFF; valid = false; }
};

class HotCueManager {
public:
    static constexpr std::size_t kNumSlots = static_cast<std::size_t>(HotCueSlot::Count);

    HotCueManager() = default;
    ~HotCueManager() = default;

    HotCueManager(const HotCueManager&) = default;
    HotCueManager& operator=(const HotCueManager&) = default;

    // Set a hot cue at the current play position
    // If slot already has a cue, it is overwritten
    void setCue(HotCueSlot slot, std::uint64_t frame, std::uint32_t color = 0xFFFFFFFF) noexcept;

    // Get hot cue point
    [[nodiscard]] const HotCuePoint& getCue(HotCueSlot slot) const noexcept;

    // Check if slot has a valid cue
    [[nodiscard]] bool hasCue(HotCueSlot slot) const noexcept;

    // Delete a hot cue
    void deleteCue(HotCueSlot slot) noexcept;

    // Call (jump to) a hot cue
    // Returns target frame if slot is valid, otherwise returns current frame
    [[nodiscard]] std::uint64_t callCue(HotCueSlot slot, std::uint64_t current_frame) const noexcept;

    // Clear all hot cues (for new track load)
    void clearAll() noexcept;

    // Get all cues (for serialization/UI)
    [[nodiscard]] const std::array<HotCuePoint, kNumSlots>& allCues() const noexcept { return cues_; }

    // Quantize frame to nearest beat (for beat-aligned hot cues)
    // beat_frames: number of frames per beat at engine sample rate
    [[nodiscard]] static std::uint64_t quantizeToBeat(std::uint64_t frame, std::uint64_t beat_frames) noexcept;

private:
    std::array<HotCuePoint, kNumSlots> cues_{};
};

}  // namespace djplayer::domain