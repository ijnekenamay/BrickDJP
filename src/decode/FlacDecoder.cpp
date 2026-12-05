#include "decode/FlacDecoder.h"

#define DR_FLAC_IMPLEMENTATION
#include <dr_flac.h>

#include <limits>

namespace brickdjp {

FlacDecoder::~FlacDecoder() {
    if (flac_) drflac_close(flac_);
}

bool FlacDecoder::open(const std::filesystem::path& path, std::string& error) {
    if (flac_) {
        drflac_close(flac_);
        flac_ = nullptr;
    }

    const std::string filename = path.string();
    flac_ = drflac_open_file(filename.c_str(), nullptr);
    if (!flac_) {
        error = "FLAC LOAD FAILED";
        return false;
    }
    if (!isValidAudioFormat(flac_->sampleRate, flac_->channels,
                            flac_->totalPCMFrameCount)) {
        error = "TRACK INVALID";
        drflac_close(flac_);
        flac_ = nullptr;
        return false;
    }

    format_ = {flac_->sampleRate, flac_->channels, flac_->totalPCMFrameCount};
    return true;
}

uint64_t FlacDecoder::readFrames(int16_t* output, uint64_t frames,
                                 std::string&) {
    if (!flac_ || !output || frames == 0) return 0;
    return drflac_read_pcm_frames_s16(flac_, frames, output);
}

bool FlacDecoder::seek(uint64_t frame) {
    return flac_ && drflac_seek_to_pcm_frame(flac_, frame) != 0;
}

const AudioFormat& FlacDecoder::format() const noexcept {
    return format_;
}

} // namespace brickdjp
