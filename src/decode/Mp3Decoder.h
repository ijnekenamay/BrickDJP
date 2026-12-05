#pragma once

#include "decode/AudioDecoder.h"

#include <dr_mp3.h>

namespace brickdjp {

class Mp3Decoder final : public AudioDecoder {
public:
    ~Mp3Decoder() override;
    bool open(const std::filesystem::path& path, std::string& error) override;
    uint64_t readFrames(int16_t* output, uint64_t frames,
                        std::string& error) override;
    bool seek(uint64_t frame) override;
    const AudioFormat& format() const noexcept override;

private:
    drmp3 mp3_{};
    AudioFormat format_{};
    bool initialized_ = false;
};

} // namespace brickdjp
