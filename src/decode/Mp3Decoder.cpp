#include "decode/Mp3Decoder.h"

#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>

#include <limits>

namespace brickdjp {

Mp3Decoder::~Mp3Decoder() {
    if (initialized_) drmp3_uninit(&mp3_);
}

bool Mp3Decoder::open(const std::filesystem::path& path, std::string& error) {
    if (initialized_) {
        drmp3_uninit(&mp3_);
        initialized_ = false;
    }

    const std::string filename = path.string();
    if (!drmp3_init_file(&mp3_, filename.c_str(), nullptr)) {
        error = "MP3 LOAD FAILED";
        return false;
    }
    initialized_ = true;
    // Streams without a Xing/Info header report an unknown length. Count it by
    // walking the frame headers (no PCM is retained).
    if (mp3_.totalPCMFrameCount == DRMP3_UINT64_MAX) {
        mp3_.totalPCMFrameCount = drmp3_get_pcm_frame_count(&mp3_);
    }
    if (!isValidAudioFormat(mp3_.sampleRate, mp3_.channels, mp3_.totalPCMFrameCount)) {
        error = "TRACK INVALID";
        drmp3_uninit(&mp3_);
        initialized_ = false;
        return false;
    }

    format_ = {mp3_.sampleRate, mp3_.channels, mp3_.totalPCMFrameCount};
    return true;
}

uint64_t Mp3Decoder::readFrames(int16_t* output, uint64_t frames,
                               std::string&) {
    if (!initialized_ || !output || frames == 0) return 0;
    return drmp3_read_pcm_frames_s16(&mp3_, frames, output);
}

bool Mp3Decoder::seek(uint64_t frame) {
    return initialized_ && drmp3_seek_to_pcm_frame(&mp3_, frame) != 0;
}

const AudioFormat& Mp3Decoder::format() const noexcept {
    return format_;
}

} // namespace brickdjp
