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
// Low-latency PCM playback via snd_pcm_* API

struct AlsaAudioConfig {
    std::string device = "default";  // ALSA device name (default, hw:0,0, etc.)
    uint32_t sample_rate = 48000;
    uint32_t channels = 2;
    uint32_t buffer_frames = 1024;    // Period size
    uint32_t periods = 4;             // Number of periods (buffer = periods * buffer_frames)
    bool mmap_mode = true;            // Use mmap mode for lower latency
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
    static void* audioThread(void* user) noexcept;
    void runAudioThread() noexcept;
    bool configurePcm() noexcept;
    void xrunRecovery() noexcept;

    snd_pcm_t* pcm_handle_ = nullptr;
    AlsaAudioConfig config_;
    audio::AudioDeviceInfo info_{};
    audio::AudioRenderCallback render_cb_ = nullptr;
    void* render_user_ = nullptr;
    std::string error_;

    std::thread audio_thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> started_{false};

    // Buffer for non-mmap mode
    std::vector<uint8_t> write_buffer_;
};

}  // namespace djplayer::platform