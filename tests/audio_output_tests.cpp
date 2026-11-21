#include "core/audio/AudioOutput.h"
#include "platform/sdl/SdlAudioOutput.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

std::atomic<int> g_callbacks{0};
std::atomic<int> g_frames{0};
double g_phase = 0.0;

void renderSine(void*,
                float* interleaved,
                std::size_t frames) noexcept {
    constexpr double kTwoPi = 6.283185307179586;
    constexpr double kFrequency = 440.0;
    constexpr double kSampleRate = 48'000.0;
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const float sample = static_cast<float>(0.25 * std::sin(g_phase));
        interleaved[frame * 2] = sample;
        interleaved[frame * 2 + 1] = sample;
        g_phase += kTwoPi * kFrequency / kSampleRate;
        if (g_phase >= kTwoPi) {
            g_phase -= kTwoPi;
        }
    }
    g_callbacks.fetch_add(1, std::memory_order_relaxed);
    g_frames.fetch_add(static_cast<int>(frames),
                       std::memory_order_relaxed);
}

void expect(bool condition) {
    if (!condition) {
        std::abort();
    }
}

}  // namespace

int main() {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);

    djplayer::platform::SdlAudioOutput output;
    output.setRenderCallback(&renderSine, nullptr);

    djplayer::audio::AudioConfig config;
    config.sample_rate = 48'000;
    config.channel_count = 2;
    config.buffer_frames = 256;
    if (!output.open(config)) {
        std::fprintf(stderr, "audio open failed: %s\n", output.lastError());
        return 1;
    }

    const djplayer::audio::AudioDeviceInfo info = output.info();
    std::printf("device=%s rate=%u channels=%u bits=%u buffer=%u float=%d\n",
                info.name.c_str(), info.sample_rate, info.channel_count,
                info.valid_bits, info.buffer_frames,
                info.is_float ? 1 : 0);
    expect(info.sample_rate == 48'000);
    expect(info.channel_count == 2);
    expect(info.valid_bits == 32);
    expect(info.is_float);
    expect(info.buffer_frames == 256);

    output.start();
    SDL_Delay(200);
    output.stop();

    std::printf("callbacks=%d frames=%d\n", g_callbacks.load(),
                g_frames.load());
    expect(g_callbacks.load() > 0);
    expect(g_frames.load() >= 256);
    return 0;
}
