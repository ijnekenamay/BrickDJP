#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace brickdjp {

struct AudioFormat {
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint64_t frames = 0;
};

constexpr uint64_t kMaxTrackSeconds = 6ull * 3600;
constexpr uint32_t kMinSampleRate = 8000;
constexpr uint32_t kMaxSampleRate = 384000;
constexpr uint32_t kMaxChannels = 8;
constexpr uint64_t kMaxAacUnits = 1200000;
constexpr uint32_t kMaxAacUnitBytes = 65536;

// Rejects zero, unknown (UINT64_MAX) and absurd file-derived values.
inline bool isValidAudioFormat(uint64_t sampleRate, uint64_t channels, uint64_t frames) {
    return channels >= 1 && channels <= kMaxChannels &&
           sampleRate >= kMinSampleRate && sampleRate <= kMaxSampleRate &&
           frames >= 1 && frames <= kMaxTrackSeconds * sampleRate;
}

class AudioDecoder {
public:
    virtual ~AudioDecoder() = default;
    virtual bool open(const std::filesystem::path& path, std::string& error) = 0;
    virtual uint64_t readFrames(int16_t* output, uint64_t frames,
                                std::string& error) = 0;
    virtual bool seek(uint64_t frame) = 0;
    virtual const AudioFormat& format() const noexcept = 0;
    // Short diagnostic text (container layout, codec parameters) for the load log.
    virtual std::string describe() const { return {}; }
};

std::unique_ptr<AudioDecoder> createAudioDecoder(const std::filesystem::path& path);
const char* audioFormatName(const std::filesystem::path& path);

} // namespace brickdjp
