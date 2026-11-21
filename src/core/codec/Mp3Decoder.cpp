#include "core/codec/Mp3Decoder.h"

// minimp3 implementation (only in this translation unit)
#define MINIMP3_IMPLEMENTATION
#include "minimp3/minimp3.h"
#include "minimp3/minimp3_ex.h"

#include <cstdio>
#include <cstring>

namespace djplayer::codec {

void Mp3Decoder::setError(const char* msg) noexcept {
    error_ = msg;
}

bool Mp3Decoder::open(const std::string& utf8_path) {
    close();

    file_ = std::fopen(utf8_path.c_str(), "rb");
    if (!file_) {
        setError("Failed to open file");
        return false;
    }

    // Initialize minimp3 frame decoder
    mp3dec_init(&dec_frame_);

    // Initialize extended decoder (supports seeking)
    int result = mp3dec_ex_open(&dec_, utf8_path.c_str(), MP3D_SEEK_TO_SAMPLE);
    if (result != 0) {
        std::fclose(file_);
        file_ = nullptr;
        setError("Failed to initialize MP3 decoder");
        return false;
    }

    // Populate stream info
    info_.sample_rate = dec_.info.hz;
    info_.channel_count = static_cast<std::uint16_t>(dec_.info.channels);
    info_.bit_depth = 16;  // minimp3 outputs 16-bit PCM
    info_.total_frames = dec_.samples / dec_.info.channels;

    current_frame_ = 0;
    return true;
}

void Mp3Decoder::close() noexcept {
    if (file_) {
        std::fclose(file_);
        file_ = nullptr;
    }
    mp3dec_ex_close(&dec_);
    current_frame_ = 0;
    info_ = AudioStreamInfo{};
    error_.clear();
}

bool Mp3Decoder::seekFrame(std::uint64_t target_frame) {
    if (!file_) {
        setError("Not open");
        return false;
    }

    // Convert frame to sample index
    const std::uint64_t target_sample = target_frame * info_.channel_count;

    // Use minimp3_ex seek to sample
    if (!mp3dec_ex_seek(&dec_, static_cast<mp3d_sample_t>(target_sample))) {
        setError("Seek failed");
        return false;
    }

    current_frame_ = target_frame;
    return true;
}

std::size_t Mp3Decoder::readFrames(float* interleaved_out, std::size_t max_frames) {
    if (!file_ || !interleaved_out) {
        setError("Not open or null buffer");
        return 0;
    }

    const std::size_t channels = info_.channel_count;
    const std::size_t frames_to_read = std::min(max_frames, static_cast<std::size_t>(kFrameBufferSize / channels));

    // Read from minimp3 extended decoder
    // mp3dec_ex_read returns number of samples read (per channel)
    mp3d_sample_t samples_read = mp3dec_ex_read(&dec_, pcm_buffer_, static_cast<int>(frames_to_read * channels));

    if (samples_read == 0) {
        return 0;  // EOF
    }

    const std::size_t samples_read_sz = static_cast<std::size_t>(samples_read);
    const std::size_t frames_read = samples_read_sz / channels;

    // Convert int16 to float32 [-1.0, +1.0]
    for (std::size_t i = 0; i < samples_read_sz; ++i) {
        float_buffer_[i] = static_cast<float>(pcm_buffer_[i]) / 32768.0f;
    }

    // Copy to output
    std::memcpy(interleaved_out, float_buffer_, frames_read * channels * sizeof(float));

    current_frame_ += frames_read;
    return frames_read;
}

}  // namespace djplayer::codec