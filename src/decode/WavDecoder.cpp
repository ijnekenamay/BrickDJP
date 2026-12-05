#include "decode/WavDecoder.h"

#define DR_WAV_IMPLEMENTATION
#include <dr_wav.h>

#include <limits>

namespace brickdjp {

WavDecoder::~WavDecoder() {
    if (initialized_) drwav_uninit(&wav_);
}

bool WavDecoder::open(const std::filesystem::path& path, std::string& error) {
    if (initialized_) {
        drwav_uninit(&wav_);
        initialized_ = false;
    }

    const std::string filename = path.string();
    if (!drwav_init_file(&wav_, filename.c_str(), nullptr)) {
        error = "WAV LOAD FAILED";
        return false;
    }
    initialized_ = true;
    if (!isValidAudioFormat(wav_.sampleRate, wav_.channels, wav_.totalPCMFrameCount)) {
        error = "TRACK INVALID";
        drwav_uninit(&wav_);
        initialized_ = false;
        return false;
    }

    format_ = {wav_.sampleRate, wav_.channels, wav_.totalPCMFrameCount};
    return true;
}

uint64_t WavDecoder::readFrames(int16_t* output, uint64_t frames, std::string&) {
    if (!initialized_ || !output || frames == 0) return 0;
    return drwav_read_pcm_frames_s16(&wav_, frames, output);
}

bool WavDecoder::seek(uint64_t frame) {
    return initialized_ && drwav_seek_to_pcm_frame(&wav_, frame) != 0;
}

const AudioFormat& WavDecoder::format() const noexcept {
    return format_;
}

} // namespace brickdjp
