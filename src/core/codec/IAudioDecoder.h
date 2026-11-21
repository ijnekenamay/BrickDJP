#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace djplayer::codec {

struct AudioStreamInfo {
    std::uint32_t sample_rate{0};
    std::uint16_t channel_count{0};
    std::uint16_t bit_depth{0};
    std::uint64_t total_frames{0};

    [[nodiscard]] double durationSeconds() const noexcept {
        return sample_rate > 0
                   ? static_cast<double>(total_frames) / static_cast<double>(sample_rate)
                   : 0.0;
    }
};

// Abstract audio decoder interface (TECHNICAL_ARCHITECTURE §6.1).
// Implementations decode source media into normalized 32-bit floating point PCM
// [-1.0f, +1.0f]. Channel count and sample rate match the source file.
// Conversion to the standard engine format (48kHz float32 stereo, FMT-007, FMT-008)
// is handled by the resampler / decoder pipeline.
class IAudioDecoder {
public:
    virtual ~IAudioDecoder() = default;

    // Opens an audio file from a UTF-8 path.
    // Returns true on success, false on failure (sets lastError).
    virtual bool open(const std::string& utf8_path) = 0;

    // Closes the current file and releases resources.
    virtual void close() noexcept = 0;

    // Returns whether a file is currently open.
    [[nodiscard]] virtual bool isOpen() const noexcept = 0;

    // Stream info (valid only when isOpen() is true).
    [[nodiscard]] virtual const AudioStreamInfo& info() const noexcept = 0;

    // Seeks to target frame (0 <= target_frame <= total_frames).
    // Returns true on success, false on failure.
    virtual bool seekFrame(std::uint64_t target_frame) = 0;

    // Current frame position in the source stream.
    [[nodiscard]] virtual std::uint64_t currentFrame() const noexcept = 0;

    // Reads up to max_frames into interleaved float32 buffer.
    // The buffer must hold at least max_frames * info().channel_count floats.
    // Returns the number of frames actually read (0 at EOF or on error).
    virtual std::size_t readFrames(float* interleaved_out,
                                   std::size_t max_frames) = 0;

    // Returns human-readable error description on failure.
    [[nodiscard]] virtual const char* lastError() const noexcept = 0;
};

}  // namespace djplayer::codec
