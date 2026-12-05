#include "audio/AudioEngine.h"
#include "decode/DecodeThread.h"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <random>
#include <string>
#include <thread>

namespace {

void writeU16(std::ofstream& file, uint16_t value) {
    file.put(static_cast<char>(value & 0xFF));
    file.put(static_cast<char>((value >> 8) & 0xFF));
}

void writeU32(std::ofstream& file, uint32_t value) {
    writeU16(file, static_cast<uint16_t>(value & 0xFFFF));
    writeU16(file, static_cast<uint16_t>(value >> 16));
}

bool writeTestWav(const std::filesystem::path& path) {
    constexpr uint32_t sampleRate = 48000;
    constexpr uint32_t frameCount = sampleRate * 30;
    constexpr uint32_t dataBytes = frameCount * 2 * sizeof(int16_t);
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;
    file.write("RIFF", 4);
    writeU32(file, 36 + dataBytes);
    file.write("WAVEfmt ", 8);
    writeU32(file, 16);
    writeU16(file, 1);
    writeU16(file, 2);
    writeU32(file, sampleRate);
    writeU32(file, sampleRate * 2 * sizeof(int16_t));
    writeU16(file, 2 * sizeof(int16_t));
    writeU16(file, 16);
    file.write("data", 4);
    writeU32(file, dataBytes);
    for (uint32_t frame = 0; frame < frameCount; ++frame) {
        const double phase = 2.0 * 3.14159265358979323846 * 440.0 *
                             static_cast<double>(frame) / sampleRate;
        const int16_t sample = static_cast<int16_t>(std::sin(phase) * 10000.0);
        writeU16(file, static_cast<uint16_t>(sample));
        writeU16(file, static_cast<uint16_t>(sample));
    }
    return file.good();
}

bool waitFor(const std::function<bool()>& condition, int milliseconds) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(milliseconds);
    while (std::chrono::steady_clock::now() < deadline) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return condition();
}

bool runEnduranceTest(int durationSeconds) {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        std::cerr << "SDL audio init failed: " << SDL_GetError() << '\n';
        return false;
    }

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
        ("brickdjp-endurance-" + std::to_string(stamp) + ".wav");
    if (!writeTestWav(path)) {
        std::cerr << "Could not create endurance audio fixture\n";
        SDL_Quit();
        return false;
    }

    bool passed = true;
    {
        brickdjp::AudioEngine audio;
        brickdjp::DecodeThread decoder(audio);
        std::string error;
        uint64_t requestId = 0;
        if (!audio.open(error) || !decoder.start(error) ||
            !decoder.load(path, requestId) ||
            !waitFor([&] {
                return audio.frames() == 30ULL * 48000ULL &&
                       audio.ringAvailableBlocks() > 0;
            }, 3000)) {
            std::cerr << "Could not initialize endurance playback: " << error << '\n';
            passed = false;
        }

        constexpr std::array<uint64_t, 8> cueSeconds{{11, 13, 15, 17, 19, 21, 23, 24}};
        std::array<uint64_t, brickdjp::kWarmTargetCount> warmTargets;
        warmTargets.fill(UINT64_MAX);
        for (std::size_t i = 0; i < cueSeconds.size(); ++i) {
            warmTargets[i + 1] = cueSeconds[i] * 48000;
        }

        if (passed) {
            decoder.setWarmTargets(warmTargets);
            if (!waitFor([&] {
                    for (uint64_t seconds : cueSeconds) {
                        if (!audio.warmCacheContains(seconds * 48000)) return false;
                    }
                    return true;
                }, 10000)) {
                std::cerr << "Endurance hot-cue warm buffers were not prepared\n";
                passed = false;
            }
        }

        if (passed) {
            std::mt19937 random(static_cast<uint32_t>(stamp));
            std::uniform_int_distribution<std::size_t> cueDistribution(
                0, cueSeconds.size() - 1);
            std::uniform_int_distribution<int> rateDistribution(-6, 6);
            std::uniform_int_distribution<int> actionDistribution(0, 3);
            const auto deadline = std::chrono::steady_clock::now() +
                                  std::chrono::seconds(durationSeconds);
            uint64_t operations = 0;
            while (std::chrono::steady_clock::now() < deadline) {
                if (audio.playing()) audio.pause();
                const uint64_t target =
                    cueSeconds[cueDistribution(random)] * 48000;
                const int action = actionDistribution(random);

                if (action == 0) {
                    const float rate = 1.0f +
                        static_cast<float>(rateDistribution(random)) * 0.01f;
                    const bool masterTempo = (operations % 2) != 0;
                    if (!audio.setRate(masterTempo ? 1.0f : rate,
                                       masterTempo, rate)) {
                        std::cerr << "Tempo command queue rejected an endurance operation\n";
                        passed = false;
                        break;
                    }
                } else if (action == 1) {
                    const bool active = (operations % 2) != 0;
                    if (!audio.setLoop(10ULL * 48000, 25ULL * 48000, active)) {
                        std::cerr << "Loop command queue rejected an endurance operation\n";
                        passed = false;
                        break;
                    }
                }

                if (!audio.seek(target, false) ||
                    !waitFor([&] {
                        return audio.position() == target &&
                               audio.ringAvailableBlocks() > 0;
                    }, 3000) ||
                    !audio.play() ||
                    !waitFor([&] { return audio.position() > target; }, 2000)) {
                    std::cerr << "Endurance playback operation did not recover after "
                              << operations << " operations (target=" << target
                              << ", position=" << audio.position()
                              << ", queued=" << audio.ringAvailableBlocks()
                              << ", generation=" << audio.generation()
                              << ", ended=" << audio.streamEnded(audio.generation())
                              << ", underruns=" << audio.underrunCount() << ")\n";
                    passed = false;
                    break;
                }

                ++operations;
                SDL_Delay(80);
                if (audio.underrunCount() != 0) {
                    std::cerr << "Endurance test detected an audio underrun after "
                              << operations << " operations\n";
                    passed = false;
                    break;
                }
            }
            audio.pause();
            if (passed && audio.underrunCount() != 0) {
                std::cerr << "Endurance test completed with audio underruns\n";
                passed = false;
            }
        }

        decoder.stop();
        audio.close();
    }

    std::error_code removeError;
    std::filesystem::remove(path, removeError);
    if (removeError) {
        std::cerr << "Could not remove endurance fixture: "
                  << removeError.message() << '\n';
        passed = false;
    }
    SDL_Quit();
    return passed;
}

} // namespace

int main(int argc, char** argv) {
    int durationSeconds = 600;
    if (argc == 3 && std::string(argv[1]) == "--duration-seconds") {
        try {
            const int parsed = std::stoi(argv[2]);
            if (parsed < 1 || parsed > 86400) {
                std::cerr << "Duration must be between 1 and 86400 seconds\n";
                return 2;
            }
            durationSeconds = parsed;
        } catch (const std::exception&) {
            std::cerr << "Invalid duration-seconds argument\n";
            return 2;
        }
    } else if (argc != 1) {
        std::cerr << "Usage: brickdjp_audio_endurance [--duration-seconds N]\n";
        return 2;
    }
    return runEnduranceTest(durationSeconds) ? 0 : 1;
}
