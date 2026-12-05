#pragma once

#include "decode/AudioDecoder.h"

#include <dr_flac.h>

namespace brickdjp {

class FlacDecoder final : public AudioDecoder {
public:
    ~FlacDecoder() override;
    bool open(const std::filesystem::path& path, std::string& error) override;
    uint64_t readFrames(int16_t* output, uint64_t frames,
                        std::string& error) override;
    bool seek(uint64_t frame) override;
    const AudioFormat& format() const noexcept override;

private:
    drflac* flac_ = nullptr;
    AudioFormat format_{};
};

} // namespace brickdjp
