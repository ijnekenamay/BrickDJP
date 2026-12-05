#pragma once

#include "decode/AudioDecoder.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

struct AAC_DECODER_INSTANCE;

namespace brickdjp {

// AAC-LC / HE-AAC in MP4 (.m4a, demuxed with minimp4) or raw ADTS (.aac),
// decoded with the dynamically linked Fraunhofer FDK AAC library.
class M4aDecoder final : public AudioDecoder {
public:
    M4aDecoder() = default;
    ~M4aDecoder() override;
    M4aDecoder(const M4aDecoder&) = delete;
    M4aDecoder& operator=(const M4aDecoder&) = delete;

    bool open(const std::filesystem::path& path, std::string& error) override;
    uint64_t readFrames(int16_t* output, uint64_t frames, std::string& error) override;
    bool seek(uint64_t frame) override;
    const AudioFormat& format() const noexcept override;
    std::string describe() const override { return info_; }

private:
    bool resetDecoder();
    void closeDecoder();
    bool decodeNextUnit();

    std::string info_;
    std::FILE* file_ = nullptr;
    uint64_t fileSize_ = 0;
    AudioFormat format_;
    AAC_DECODER_INSTANCE* decoder_ = nullptr;

    std::vector<uint8_t> config_;
    std::vector<uint64_t> unitOffset_;
    std::vector<uint32_t> unitSize_;
    std::vector<uint8_t> unitBuffer_;
    std::vector<int16_t> pcm_;

    uint32_t frameSize_ = 0;
    uint32_t channels_ = 0;
    uint64_t priming_ = 0;
    uint64_t nextUnit_ = 0;
    uint64_t pcmFrames_ = 0;
    uint64_t pcmPos_ = 0;
    uint64_t skip_ = 0;
    uint64_t outPos_ = 0;
    bool needReset_ = false;
};

} // namespace brickdjp
