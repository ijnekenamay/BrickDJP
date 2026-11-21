#pragma once

#include "core/audio/AudioOutput.h"

#include <SDL_audio.h>

#include <cstdint>
#include <string>

namespace djplayer::platform {

// SDL2 host backend. The target hardware backend is ALSA direct; this class
// exists so the same engine callback can be exercised on the development host
// and in automated smoke tests (TECHNICAL_ARCHITECTURE §7).
class SdlAudioOutput final : public audio::IAudioOutput {
public:
    SdlAudioOutput() = default;
    ~SdlAudioOutput() override;

    SdlAudioOutput(const SdlAudioOutput&) = delete;
    SdlAudioOutput& operator=(const SdlAudioOutput&) = delete;

    bool open(const audio::AudioConfig& config) override;
    void start() override;
    void stop() noexcept override;
    [[nodiscard]] audio::AudioDeviceInfo info() const override {
        return info_;
    }
    [[nodiscard]] const char* lastError() const noexcept override {
        return error_.c_str();
    }

    void setRenderCallback(audio::AudioRenderCallback callback,
                           void* user) noexcept;

private:
    static void sdlCallback(void* user, Uint8* stream, int length) noexcept;
    void close() noexcept;

    SDL_AudioDeviceID device_id_{0};
    audio::AudioDeviceInfo info_{};
    audio::AudioRenderCallback render_{nullptr};
    void* render_user_{nullptr};
    std::string error_;
    bool initialized_{false};
    bool opened_{false};
    bool started_{false};
};

}  // namespace djplayer::platform
