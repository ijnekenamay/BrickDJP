#include "audio/AudioEngine.h"

#include <SDL.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <thread>
#include <vector>

namespace {

bool waitFor(const std::function<bool()>& condition, int milliseconds) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(milliseconds);
    while (std::chrono::steady_clock::now() < deadline) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return condition();
}

} // namespace

int main() {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        std::cerr << "SDL init failed: " << SDL_GetError() << '\n';
        return 1;
    }

    int result = 0;
    {
        brickdjp::AudioEngine audio;
        std::string error;
        if (!audio.open(error)) {
            std::cerr << "Audio open failed: " << error << '\n';
            result = 1;
        } else {
            constexpr uint64_t kFrames = 480000;
            constexpr uint64_t kJumpFrame = 48000;
            const uint64_t generation = audio.beginTrackLoad();
            audio.publishTrackInfo(generation, kFrames, 48000);

            std::vector<int16_t> warm(brickdjp::kWarmWindowFrames * 2, 0);
            for (std::size_t frame = 0; frame < brickdjp::kWarmWindowFrames; ++frame) {
                const double phase = 2.0 * 3.14159265358979323846 * 220.0 *
                                     static_cast<double>(frame) / 48000.0;
                const int16_t sample = static_cast<int16_t>(std::sin(phase) * 8000.0);
                warm[frame * 2] = sample;
                warm[frame * 2 + 1] = sample;
            }
            if (!audio.publishWarmRegion(0, audio.trackGeneration(), audio.warmCacheKey(),
                                         0, warm.data(), brickdjp::kWarmWindowFrames)) {
                std::cerr << "Could not publish warm region\n";
                result = 1;
            } else if (!waitFor([&] { return audio.audioThreadPriorityAttempted(); }, 1000)) {
                // Wait for the audio callback to be alive before timing the jump.
            }

            if (result == 0) {
                const uint64_t hitsBefore = audio.warmHitCount();
                const auto started = std::chrono::steady_clock::now();
                if (!audio.seek(kJumpFrame, true) || !audio.play()) {
                    std::cerr << "Could not start warm jump\n";
                    result = 1;
                } else if (!waitFor([&] {
                               return audio.warmHitCount() > hitsBefore &&
                                      audio.warmPlaybackGeneration() ==
                                          audio.generation();
                           }, 200)) {
                    std::cerr << "Warm jump was not claimed\n";
                    result = 1;
                } else {
                    const double elapsedMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - started).count();
                    std::cout << "warm jump latency: " << elapsedMs << " ms\n";
                    if (elapsedMs > 20.0) {
                        std::cerr << "Warm jump exceeded 20 ms\n";
                        result = 1;
                    }
                }
            }
            audio.close();
        }
    }
    SDL_Quit();
    return result;
}
