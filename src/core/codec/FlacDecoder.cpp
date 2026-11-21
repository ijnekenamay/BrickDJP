#include "core/codec/FlacDecoder.h"

// dr_flac implementation (only in this translation unit)
#define DR_FLAC_IMPLEMENTATION
#include "dr_libs/dr_flac.h"

#include <vector>
#include <cstring>

namespace djplayer::codec {

void FlacDecoder::setError(const char* msg) noexcept {
    error_ = msg;
}

bool FlacDecoder::open(const std::string& utf8_path) {
    close();

    // Open FLAC file with dr_flac
    decoder_ = drflac_open_file(utf8_path.c_str(), nullptr);
    if (!decoder_) {
        setError("Failed to open FLAC file");
        return false;
    }

    // Populate stream info
    info_.sample_rate = decoder_->sampleRate;
    info_.channel_count = static_cast<std::uint16_t>(decoder_->channels);
    info_.bit_depth = static_cast<std::uint16_t>(decoder_->bitsPerSample);
    info_.total_frames = static_cast<std::uint64_t>(decoder_->totalPCMFrameCount);

    // No intermediate buffer needed - dr_flac reads directly to float32
    // float_buffer_ is kept for potential future use but not currently required

    current_frame_ = 0;
    return true;
}

void FlacDecoder::close() noexcept {
    if (decoder_) {
        drflac_close(decoder_);
        decoder_ = nullptr;
    }
    current_frame_ = 0;
    info_ = AudioStreamInfo{};
    error_.clear();
    // float_buffer_.clear();  // Not currently used
}

bool FlacDecoder::seekFrame(std::uint64_t target_frame) {
    if (!decoder_) {
        setError("Not open");
        return false;
    }

    if (target_frame > info_.total_frames) {
        target_frame = info_.total_frames;
    }

    // dr_flac seek takes frame index (per channel)
    if (!drflac_seek_to_pcm_frame(decoder_, target_frame)) {
        setError("Seek failed");
        return false;
    }

    current_frame_ = target_frame;
    return true;
}

std::size_t FlacDecoder::readFrames(float* interleaved_out, std::size_t max_frames) {
    if (!decoder_ || !interleaved_out) {
        setError("Not open or null buffer");
        return 0;
    }

    // dr_flac reads directly to float32
    const drflac_uint64 frames_read = drflac_read_pcm_frames_f32(
        decoder_, max_frames, interleaved_out);

    if (frames_read == 0) {
        return 0;  // EOF
    }

    current_frame_ += frames_read;
    return static_cast<std::size_t>(frames_read);
}

}  // namespace djplayer::codec