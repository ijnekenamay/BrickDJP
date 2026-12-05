#pragma once

#include "decode/AudioDecoder.h"

#include <dr_wav.h>

namespace brickdjp {

class WavDecoder final : public AudioDecoder {
public:
    ~WavDecoder() override;
    bool open(const std::filesystem::path& path, std::string& error) override;
    uint64_t readFrames(int16_t* output, uint64_t frames,
                        std::string& error) override;
    bool seek(uint64_t frame) override;
    const AudioFormat& format() const noexcept override;

private:
    drwav wav_{};
    AudioFormat format_{};
    bool initialized_ = false;
};

} // namespace brickdjp
