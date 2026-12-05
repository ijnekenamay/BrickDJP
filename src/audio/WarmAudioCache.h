#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>

namespace brickdjp {

constexpr std::size_t kWarmTargetCount = 11;
constexpr std::size_t kWarmCacheSlotCount = kWarmTargetCount + 1;
constexpr std::size_t kWarmBeforeFrames = 48000;
constexpr std::size_t kWarmAfterFrames = 144000;
constexpr std::size_t kWarmWindowFrames = (kWarmBeforeFrames + kWarmAfterFrames) * 2;

struct WarmWindow {
    uint64_t startFrame = 0;
    std::size_t frames = 0;
    double sourceStep = 1.0;
    const int16_t* samples = nullptr;
};

class WarmAudioCache {
public:
    WarmAudioCache() : slots_(new Slot[kWarmCacheSlotCount]) {}

    bool publish(std::size_t index, uint64_t trackGeneration, uint64_t cacheKey,
                 uint64_t startFrame, const int16_t* samples, std::size_t frames,
                 double sourceStep) noexcept {
        if (index >= kWarmCacheSlotCount || !samples || frames == 0 ||
            frames > kWarmWindowFrames || sourceStep <= 0.0) {
            return false;
        }

        Slot& slot = slots_[index];
        for (;;) {
            uint8_t state = slot.state.load(std::memory_order_acquire);
            if (state == State::Empty || state == State::Ready) {
                if (slot.state.compare_exchange_weak(state, State::Writing,
                                                     std::memory_order_acquire)) {
                    break;
                }
                continue;
            }
            if (state != State::Inspecting) return false;
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }

        std::memcpy(slot.samples.data(), samples, frames * 2 * sizeof(int16_t));
        slot.trackGeneration = trackGeneration;
        slot.cacheKey = cacheKey;
        slot.startFrame = startFrame;
        slot.frames = frames;
        slot.sourceStep = sourceStep;
        slot.state.store(State::Ready, std::memory_order_release);
        return true;
    }

    bool claim(uint64_t trackGeneration, uint64_t cacheKey, uint64_t frame,
               std::size_t& index, WarmWindow& window) noexcept {
        for (std::size_t i = 0; i < kWarmCacheSlotCount; ++i) {
            Slot& slot = slots_[i];
            uint8_t expected = State::Ready;
            if (!slot.state.compare_exchange_strong(expected, State::Reading,
                                                    std::memory_order_acquire)) {
                continue;
            }
            const double endFrame = static_cast<double>(slot.startFrame) +
                                    static_cast<double>(slot.frames) * slot.sourceStep;
            if (slot.trackGeneration == trackGeneration && slot.cacheKey == cacheKey &&
                static_cast<double>(frame) >= static_cast<double>(slot.startFrame) &&
                static_cast<double>(frame) < endFrame) {
                index = i;
                window = {slot.startFrame, slot.frames, slot.sourceStep,
                          slot.samples.data()};
                return true;
            }
            slot.state.store(State::Ready, std::memory_order_release);
        }
        return false;
    }

    void release(std::size_t index) noexcept {
        if (index >= kWarmCacheSlotCount) return;
        uint8_t expected = State::Reading;
        slots_[index].state.compare_exchange_strong(expected, State::Ready,
                                                    std::memory_order_release);
    }

    void clear(std::size_t index) noexcept {
        if (index >= kWarmCacheSlotCount) return;
        uint8_t expected = State::Ready;
        slots_[index].state.compare_exchange_strong(expected, State::Empty,
                                                    std::memory_order_acq_rel);
    }

    void invalidateAll() noexcept {
        for (std::size_t i = 0; i < kWarmCacheSlotCount; ++i) clear(i);
    }

    bool contains(uint64_t trackGeneration, uint64_t cacheKey,
                  uint64_t frame) const noexcept {
        for (std::size_t i = 0; i < kWarmCacheSlotCount; ++i) {
            const Slot& slot = slots_[i];
            uint8_t expected = State::Ready;
            if (!slot.state.compare_exchange_strong(expected, State::Inspecting,
                                                    std::memory_order_acquire)) {
                continue;
            }
            const double endFrame = static_cast<double>(slot.startFrame) +
                                    static_cast<double>(slot.frames) * slot.sourceStep;
            const bool found = slot.trackGeneration == trackGeneration &&
                slot.cacheKey == cacheKey &&
                static_cast<double>(frame) >= static_cast<double>(slot.startFrame) &&
                static_cast<double>(frame) < endFrame;
            slot.state.store(State::Ready, std::memory_order_release);
            if (found) return true;
        }
        return false;
    }

    bool writable(std::size_t index) const noexcept {
        if (index >= kWarmCacheSlotCount) return false;
        const uint8_t state = slots_[index].state.load(std::memory_order_acquire);
        return state == State::Empty || state == State::Ready;
    }

    bool regionEnd(std::size_t index, uint64_t trackGeneration, uint64_t cacheKey,
                   uint64_t& endFrame) const noexcept {
        if (index >= kWarmCacheSlotCount) return false;
        const Slot& slot = slots_[index];
        if (slot.state.load(std::memory_order_acquire) != State::Reading ||
            slot.trackGeneration != trackGeneration || slot.cacheKey != cacheKey) {
            return false;
        }
        endFrame = static_cast<uint64_t>(
            static_cast<double>(slot.startFrame) +
            static_cast<double>(slot.frames) * slot.sourceStep);
        return true;
    }

private:
    enum State : uint8_t {
        Empty,
        Writing,
        Ready,
        Reading,
        Inspecting
    };

    struct Slot {
        mutable std::atomic<uint8_t> state{State::Empty};
        uint64_t trackGeneration = 0;
        uint64_t cacheKey = 0;
        uint64_t startFrame = 0;
        std::size_t frames = 0;
        double sourceStep = 1.0;
        std::array<int16_t, kWarmWindowFrames * 2> samples{};
    };

    std::unique_ptr<Slot[]> slots_;
};

} // namespace brickdjp
