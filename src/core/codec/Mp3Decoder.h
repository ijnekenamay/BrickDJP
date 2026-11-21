#pragma once

#include "core/codec/IAudioDecoder.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

// minimp3 forward declarations (implementation in Mp3Decoder.cpp)
#define MINIMP3_NO_SIMD
#define MINIMP3_NONSTANDARD_BUT_LOGICAL
#include "minimp3/minimp3.h"
#include "minimp3/minimp3_ex.h"

namespace djplayer::codec {

// MP3 decoder using minimp3 (single-header, no dependencies)
// Supports: MP3 Layer I/II/III, VBR, CBR, ID3v2 skipping
class Mp3Decoder final : public IAudioDecoder {
public:
    Mp3Decoder() = default;
    ~Mp3Decoder() override { close(); }

    Mp3Decoder(const Mp3Decoder&) = delete;
    Mp3Decoder& operator=(const Mp3Decoder&) = delete;

    [[nodiscard]] bool open(const std::string& utf8_path) override;
    void close() noexcept override;
    [[nodiscard]] bool isOpen() const noexcept override { return file_ != nullptr; }

    [[nodiscard]] const AudioStreamInfo& info() const noexcept override { return info_; }

    [[nodiscard]] bool seekFrame(std::uint64_t target_frame) override;
    [[nodiscard]] std::uint64_t currentFrame() const noexcept override { return current_frame_; }

    std::size_t readFrames(float* interleaved_out, std::size_t max_frames) override;

    [[nodiscard]] const char* lastError() const noexcept override { return error_.c_str(); }

private:
    // minimp3 extended decoder for seeking support
    mp3dec_ex_t dec_{};
    mp3dec_t dec_frame_{};

    FILE* file_ = nullptr;
    std::string error_;
    AudioStreamInfo info_{};
    std::uint64_t current_frame_ = 0;

    // Decode buffer
    static constexpr std::size_t kFrameBufferSize = 1152 * 2;  // max MP3 frame samples * stereo
    std::int16_t pcm_buffer_[kFrameBufferSize];
    float float_buffer_[kFrameBufferSize];

    void setError(const char* msg) noexcept;
};

}  // namespace djplayer::codec