#pragma once

#include <cstddef>
#include <memory>
#include <atomic>

namespace djplayer::audio {

class PcmRingBuffer {
public:
    explicit PcmRingBuffer(std::size_t capacity_frames);

    PcmRingBuffer(const PcmRingBuffer&) = delete;
    PcmRingBuffer& operator=(const PcmRingBuffer&) = delete;

    [[nodiscard]] std::size_t write(
        const float* interleaved_frames,
        std::size_t frame_count) noexcept;
    [[nodiscard]] std::size_t read(float* interleaved_frames,
                                   std::size_t frame_count) noexcept;

    [[nodiscard]] std::size_t readableFrames() const noexcept;
    [[nodiscard]] std::size_t writableFrames() const noexcept;
    [[nodiscard]] std::size_t capacityFrames() const noexcept;
    void clear() noexcept;

private:
    static constexpr std::size_t kChannels = 2;

    std::unique_ptr<float[]> samples_;
    std::size_t capacity_frames_;
    std::atomic<std::size_t> write_position_{0};
    std::atomic<std::size_t> read_position_{0};
};

}  // namespace djplayer::audio
