#include "platform/sdl/SdlAudioOutput.h"

#include <SDL.h>

#include <cstring>

namespace djplayer::platform {

SdlAudioOutput::~SdlAudioOutput() { close(); }

void SdlAudioOutput::setRenderCallback(audio::AudioRenderCallback callback,
                                       void* user) noexcept {
    render_ = callback;
    render_user_ = user;
}

bool SdlAudioOutput::open(const audio::AudioConfig& config) {
    close();
    error_.clear();

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        error_ = SDL_GetError();
        return false;
    }
    initialized_ = true;

    SDL_AudioSpec desired{};
    desired.freq = static_cast<int>(config.sample_rate);
    desired.format = AUDIO_F32SYS;
    desired.channels = static_cast<Uint8>(config.channel_count);
    desired.samples = config.buffer_frames;
    desired.callback = &SdlAudioOutput::sdlCallback;
    desired.userdata = this;

    SDL_AudioSpec obtained{};
    device_id_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, 0);
    if (device_id_ == 0) {
        error_ = SDL_GetError();
        close();
        return false;
    }

    if (obtained.freq != desired.freq ||
        obtained.channels != desired.channels ||
        obtained.format != desired.format) {
        error_ = "audio device opened with an unexpected stream format";
        close();
        return false;
    }

    const char* driver = SDL_GetCurrentAudioDriver();
    info_.name = driver != nullptr ? driver : "unknown";
    info_.sample_rate = static_cast<std::uint32_t>(obtained.freq);
    info_.channel_count = obtained.channels;
    info_.valid_bits = static_cast<std::uint16_t>(
        SDL_AUDIO_BITSIZE(obtained.format));
    info_.buffer_frames = obtained.samples;
    info_.is_float = SDL_AUDIO_ISFLOAT(obtained.format) != 0;
    opened_ = true;
    return true;
}

void SdlAudioOutput::start() {
    if (device_id_ == 0 || started_) {
        return;
    }
    SDL_PauseAudioDevice(device_id_, 0);
    started_ = true;
}

void SdlAudioOutput::stop() noexcept {
    if (device_id_ == 0 || !started_) {
        return;
    }
    SDL_PauseAudioDevice(device_id_, 1);
    started_ = false;
}

void SdlAudioOutput::close() noexcept {
    stop();
    if (device_id_ != 0) {
        SDL_CloseAudioDevice(device_id_);
        device_id_ = 0;
    }
    if (initialized_) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        initialized_ = false;
    }
    opened_ = false;
}

void SdlAudioOutput::sdlCallback(void* user,
                                 Uint8* stream,
                                 int length) noexcept {
    auto* output = static_cast<SdlAudioOutput*>(user);
    if (output == nullptr || output->info_.channel_count == 0) {
        std::memset(stream, 0, static_cast<std::size_t>(length));
        return;
    }

    const std::size_t bytes_per_frame =
        sizeof(float) * output->info_.channel_count;
    const std::size_t frames =
        static_cast<std::size_t>(length) / bytes_per_frame;
    if (output->render_ == nullptr) {
        std::memset(stream, 0, static_cast<std::size_t>(length));
        return;
    }

    output->render_(output->render_user_,
                    reinterpret_cast<float*>(stream), frames);
}

}  // namespace djplayer::platform
