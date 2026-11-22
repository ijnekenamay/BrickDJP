#include "core/audio/PcmRingBuffer.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace djplayer::audio {

PcmRingBuffer::PcmRingBuffer(std::size_t capacity_frames)
    : capacity_frames_(capacity_frames) {
    if (capacity_frames == 0 ||
        capacity_frames >
            std::numeric_limits<std::size_t>::max() / kChannels) {
        throw std::invalid_argument(
            "PCM ring capacity must be a positive frame count");
    }
    samples_ = std::make_unique<float[]>(capacity_frames * kChannels);
}

std::size_t PcmRingBuffer::write(const float* interleaved_frames,
                                 std::size_t frame_count) noexcept {
    if (interleaved_frames == nullptr || frame_count == 0) {
        return 0;
    }

    const std::size_t frames_to_write =
        std::min(frame_count, writableFrames());
    const std::size_t write_position =
        write_position_.load(std::memory_order_relaxed);
    const std::size_t write_index = write_position % capacity_frames_;
    const std::size_t first_frames =
        std::min(frames_to_write, capacity_frames_ - write_index);

    std::memcpy(samples_.get() + write_index * kChannels,
                interleaved_frames,
                first_frames * kChannels * sizeof(float));

    const std::size_t remaining_frames = frames_to_write - first_frames;
    if (remaining_frames > 0) {
        std::memcpy(samples_.get(),
                    interleaved_frames + first_frames * kChannels,
                    remaining_frames * kChannels * sizeof(float));
    }

    write_position_.store(write_position + frames_to_write,
                          std::memory_order_release);
    return frames_to_write;
}

std::size_t PcmRingBuffer::read(float* interleaved_frames,
                                std::size_t frame_count) noexcept {
    if (interleaved_frames == nullptr || frame_count == 0) {
        return 0;
    }

    const std::size_t frames_to_read =
        std::min(frame_count, readableFrames());
    const std::size_t read_position =
        read_position_.load(std::memory_order_relaxed);
    const std::size_t read_index = read_position % capacity_frames_;
    const std::size_t first_frames =
        std::min(frames_to_read, capacity_frames_ - read_index);

    std::memcpy(interleaved_frames,
                samples_.get() + read_index * kChannels,
                first_frames * kChannels * sizeof(float));

    const std::size_t remaining_frames = frames_to_read - first_frames;
    if (remaining_frames > 0) {
        std::memcpy(interleaved_frames + first_frames * kChannels,
                    samples_.get(),
                    remaining_frames * kChannels * sizeof(float));
    }

    read_position_.store(read_position + frames_to_read,
                         std::memory_order_release);
    return frames_to_read;
}

std::size_t PcmRingBuffer::readableFrames() const noexcept {
    return write_position_.load(std::memory_order_acquire) -
           read_position_.load(std::memory_order_acquire);
}

std::size_t PcmRingBuffer::writableFrames() const noexcept {
    return capacity_frames_ - readableFrames();
}

std::size_t PcmRingBuffer::capacityFrames() const noexcept {
    return capacity_frames_;
}

void PcmRingBuffer::clear() noexcept {
    read_position_.store(write_position_.load(std::memory_order_relaxed),
                         std::memory_order_release);
}

}  // namespace djplayer::audio
