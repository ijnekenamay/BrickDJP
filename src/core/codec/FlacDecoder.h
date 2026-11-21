#pragma once

#include "core/codec/IAudioDecoder.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// dr_flac forward declaration (implementation in FlacDecoder.cpp)
#include "dr_libs/dr_flac.h"

namespace djplayer::codec {

// FLAC decoder using dr_flac (single-header, no dependencies)
// Supports: FLAC native and Ogg FLAC, all block sizes, all bit depths
class FlacDecoder final : public IAudioDecoder {
public:
    FlacDecoder() = default;
    ~FlacDecoder() override { close(); }

    FlacDecoder(const FlacDecoder&) = delete;
    FlacDecoder& operator=(const FlacDecoder&) = delete;

    [[nodiscard]] bool open(const std::string& utf8_path) override;
    void close() noexcept override;
    [[nodiscard]] bool isOpen() const noexcept override { return decoder_ != nullptr; }

    [[nodiscard]] const AudioStreamInfo& info() const noexcept override { return info_; }

    [[nodiscard]] bool seekFrame(std::uint64_t target_frame) override;
    [[nodiscard]] std::uint64_t currentFrame() const noexcept override { return current_frame_; }

    std::size_t readFrames(float* interleaved_out, std::size_t max_frames) override;

    [[nodiscard]] const char* lastError() const noexcept override { return error_.c_str(); }

private:
    drflac* decoder_ = nullptr;
    std::string error_;
    AudioStreamInfo info_{};
    std::uint64_t current_frame_ = 0;

    // Buffer for format conversion
    std::vector<float> float_buffer_;

    void setError(const char* msg) noexcept;
};

}  // namespace djplayer::codec