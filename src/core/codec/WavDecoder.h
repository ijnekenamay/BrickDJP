#pragma once

#include "core/codec/IAudioDecoder.h"

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace djplayer::codec {

enum class WavFormatType : std::uint16_t {
    Unknown = 0,
    Pcm = 1,
    IeeeFloat = 3,
    Extensible = 0xFFFE,
};

class WavDecoder final : public IAudioDecoder {
public:
    WavDecoder();
    ~WavDecoder() override;

    WavDecoder(const WavDecoder&) = delete;
    WavDecoder& operator=(const WavDecoder&) = delete;
    WavDecoder(WavDecoder&&) noexcept;
    WavDecoder& operator=(WavDecoder&&) noexcept;

    bool open(const std::string& utf8_path) override;
    void close() noexcept override;
    [[nodiscard]] bool isOpen() const noexcept override;
    [[nodiscard]] const AudioStreamInfo& info() const noexcept override;
    bool seekFrame(std::uint64_t target_frame) override;
    [[nodiscard]] std::uint64_t currentFrame() const noexcept override;
    std::size_t readFrames(float* interleaved_out,
                           std::size_t max_frames) override;
    [[nodiscard]] const char* lastError() const noexcept override;

private:
    bool parseHeader();
    void setError(std::string message);

    std::ifstream file_;
    AudioStreamInfo info_{};
    std::uint64_t current_frame_{0};
    std::uint64_t data_chunk_offset_{0};
    std::uint64_t data_chunk_size_{0};
    std::uint16_t bytes_per_frame_{0};
    WavFormatType format_type_{WavFormatType::Unknown};
    std::string error_;
    std::vector<std::uint8_t> read_buffer_;
};

}  // namespace djplayer::codec
