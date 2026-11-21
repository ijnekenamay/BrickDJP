#include "core/domain/HotCue.h"

#include <algorithm>

namespace djplayer::domain {

void HotCueManager::setCue(HotCueSlot slot, std::uint64_t frame, std::uint32_t color) noexcept {
    const std::size_t idx = static_cast<std::size_t>(slot);
    if (idx >= kNumSlots) return;

    cues_[idx].frame = frame;
    cues_[idx].color = color;
    cues_[idx].valid = true;
}

const HotCuePoint& HotCueManager::getCue(HotCueSlot slot) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(slot);
    static const HotCuePoint empty{};
    if (idx >= kNumSlots) return empty;
    return cues_[idx];
}

bool HotCueManager::hasCue(HotCueSlot slot) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(slot);
    if (idx >= kNumSlots) return false;
    return cues_[idx].valid;
}

void HotCueManager::deleteCue(HotCueSlot slot) noexcept {
    const std::size_t idx = static_cast<std::size_t>(slot);
    if (idx >= kNumSlots) return;
    cues_[idx].clear();
}

std::uint64_t HotCueManager::callCue(HotCueSlot slot, std::uint64_t current_frame) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(slot);
    if (idx >= kNumSlots) return current_frame;
    return cues_[idx].valid ? cues_[idx].frame : current_frame;
}

void HotCueManager::clearAll() noexcept {
    for (auto& cue : cues_) {
        cue.clear();
    }
}

std::uint64_t HotCueManager::quantizeToBeat(std::uint64_t frame, std::uint64_t beat_frames) noexcept {
    if (beat_frames == 0) return frame;
    // Round to nearest beat
    return ((frame + beat_frames / 2) / beat_frames) * beat_frames;
}

}  // namespace djplayer::domain