#pragma once

#include "decode/AudioDecoder.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace brickdjp {

class AiffDecoder final : public AudioDecoder {
public:
    ~AiffDecoder() override;
    bool open(const std::filesystem::path& path, std::string& error) override;
    uint64_t readFrames(int16_t* output, uint64_t frames,
                        std::string& error) override;
    bool seek(uint64_t frame) override;
    const AudioFormat& format() const noexcept override;
    std::string describe() const override;

private:
    enum class SampleKind { IntegerBigEndian, IntegerLittleEndian, FloatBigEndian };

    std::FILE* file_ = nullptr;
    AudioFormat format_{};
    uint64_t dataOffset_ = 0;
    uint64_t position_ = 0;
    uint32_t bytesPerSample_ = 0;
    uint32_t bitsPerSample_ = 0;
    SampleKind sampleKind_ = SampleKind::IntegerBigEndian;
    std::string compression_ = "NONE";
    std::vector<uint8_t> buffer_;
};

} // namespace brickdjp
