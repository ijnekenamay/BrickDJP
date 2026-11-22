#pragma once

#include "core/audio/AudioOutput.h"

#include <alsa/asoundlib.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace djplayer::platform {

// ALSA audio backend for TrimUI Brick Pro
// Low-latency PCM playback via snd_pcm_* API with format fallback.
//
// We deliberately use blocking RW access (SND_PCM_ACCESS_RW_INTERLEAVED) for
// every format. The mmap path only works for formats whose sample type matches
// the engine's native float32, and mixing mmap/RW depending on the negotiated
// format caused the access mode to change after hw_params had been applied.

struct AlsaAudioConfig {
    std::string device = "default";   // ALSA device name (default, hw:0,0, etc.)
    uint32_t sample_rate = 48000;
    uint32_t channels = 2;
    uint32_t buffer_frames = 1024;    // Requested period size (frames)
    uint32_t periods = 4;             // Number of periods (buffer = periods * period)
};

class AlsaAudioOutput final : public audio::IAudioOutput {
public:
    AlsaAudioOutput() = default;
    ~AlsaAudioOutput() override;

    AlsaAudioOutput(const AlsaAudioOutput&) = delete;
    AlsaAudioOutput& operator=(const AlsaAudioOutput&) = delete;

    [[nodiscard]] bool open(const audio::AudioConfig& config) override;
    void start() override;
    void stop() noexcept override;

    [[nodiscard]] audio::AudioDeviceInfo info() const override { return info_; }
    [[nodiscard]] const char* lastError() const noexcept override { return error_.c_str(); }

    void setRenderCallback(audio::AudioRenderCallback callback, void* user) noexcept;

private:
    void runAudioThread() noexcept;
    bool tryFormat(snd_pcm_format_t fmt) noexcept;
    void convertAndWrite(const float* src, uint8_t* dst, uint32_t frames) noexcept;
    int xrunRecovery(int err) noexcept;

    snd_pcm_t* pcm_handle_ = nullptr;
    AlsaAudioConfig config_;
    snd_pcm_format_t hw_format_ = SND_PCM_FORMAT_UNKNOWN;
    std::size_t hw_bytes_per_sample_ = 4;  // physical width (S24_LE is 4 bytes)

    // Negotiaged hardware parameters (authoritative, not the requested ones)
    snd_pcm_uframes_t period_frames_ = 0;
    snd_pcm_uframes_t buffer_frames_ = 0;

    audio::AudioDeviceInfo info_{};
    audio::AudioRenderCallback render_cb_ = nullptr;
    void* render_user_ = nullptr;
    std::string error_;

    std::thread audio_thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> started_{false};

    // Render thread scratch buffers (allocated in open(), never in the loop)
    std::vector<float> float_buffer_;     // period_frames * channels floats
    std::vector<uint8_t> write_buffer_;   // period_frames * channels * hw_bps bytes
};

}  // namespace djplayer::platform
