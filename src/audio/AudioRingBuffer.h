#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

namespace brickdjp {

constexpr std::size_t kAudioBlockFrames = 1024;
constexpr std::size_t kAudioRingBlocks = 1406;

struct AudioBlock {
    uint64_t generation = 0;
    uint64_t startFrame = 0;
    std::size_t frames = 0;
    double sourceStep = 1.0;
    std::array<int16_t, kAudioBlockFrames * 2> samples{};
};

class AudioRingBuffer {
public:
    AudioRingBuffer() : blocks_(new AudioBlock[kAudioRingBlocks]) {}

    bool tryPush(uint64_t generation, uint64_t startFrame,
                 const int16_t* samples, std::size_t frames,
                 double sourceStep = 1.0) noexcept {
        if (frames == 0 || frames > kAudioBlockFrames) return false;
        const uint64_t write = write_.load(std::memory_order_relaxed);
        const uint64_t read = read_.load(std::memory_order_acquire);
        if (write - read >= kAudioRingBlocks) return false;

        AudioBlock& block = blocks_[write % kAudioRingBlocks];
        block.generation = generation;
        block.startFrame = startFrame;
        block.frames = frames;
        block.sourceStep = sourceStep;
        std::memcpy(block.samples.data(), samples, frames * 2 * sizeof(int16_t));
        write_.store(write + 1, std::memory_order_release);
        return true;
    }

    const AudioBlock* front() const noexcept {
        const uint64_t read = read_.load(std::memory_order_relaxed);
        if (read == write_.load(std::memory_order_acquire)) return nullptr;
        return &blocks_[read % kAudioRingBlocks];
    }

    const AudioBlock* next() const noexcept {
        const uint64_t read = read_.load(std::memory_order_relaxed);
        const uint64_t write = write_.load(std::memory_order_acquire);
        if (write - read < 2) return nullptr;
        return &blocks_[(read + 1) % kAudioRingBlocks];
    }

    const int16_t* peekFrame(std::size_t offset) const noexcept {
        const uint64_t read = read_.load(std::memory_order_relaxed);
        const uint64_t write = write_.load(std::memory_order_acquire);
        for (uint64_t index = read; index < write; ++index) {
            const AudioBlock& block = blocks_[index % kAudioRingBlocks];
            if (offset < block.frames) return block.samples.data() + offset * 2;
            offset -= block.frames;
        }
        return nullptr;
    }

    void pop() noexcept {
        read_.fetch_add(1, std::memory_order_release);
    }

    // Producer-side truncation for continuous tempo changes: keep
    // the first keepBlocks queued blocks, drop the rest, and return
    // the source frame where kept audio ends (UINT64_MAX if nothing
    // was dropped). The callback only reads front/next, so keeping
    // at least 2 blocks is race-free against playback.
    uint64_t truncate(uint64_t keepBlocks) noexcept {
        const uint64_t read = read_.load(std::memory_order_acquire);
        const uint64_t write = write_.load(std::memory_order_relaxed);
        if (write - read <= keepBlocks || keepBlocks < 2) return UINT64_MAX;
        const AudioBlock& last = blocks_[(read + keepBlocks - 1) % kAudioRingBlocks];
        const uint64_t endFrame = last.startFrame + static_cast<uint64_t>(
            static_cast<double>(last.frames) * last.sourceStep);
        write_.store(read + keepBlocks, std::memory_order_release);
        return endFrame;
    }

    uint64_t availableBlocks() const noexcept {
        return write_.load(std::memory_order_acquire) -
               read_.load(std::memory_order_acquire);
    }

private:
    std::unique_ptr<AudioBlock[]> blocks_;
    alignas(64) std::atomic<uint64_t> read_{0};
    alignas(64) std::atomic<uint64_t> write_{0};
};

} // namespace brickdjp
