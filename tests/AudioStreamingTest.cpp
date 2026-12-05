#include "audio/AudioEngine.h"
#include "decode/DecodeThread.h"

#include <SDL.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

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
    constexpr uint32_t sampleRate = 44100;
    constexpr uint32_t frameCount = sampleRate * 4;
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
        const int16_t sample = static_cast<int16_t>(std::sin(phase) * 12000.0);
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

bool verifyStreamingFile(const std::filesystem::path& path) {
    brickdjp::AudioEngine audio;
    brickdjp::DecodeThread decoder(audio);
    std::string error;
    if (!audio.open(error)) {
        std::cerr << "Could not open audio device for " << path << ": " << error << '\n';
        return false;
    }
    if (!decoder.start(error)) {
        std::cerr << "Could not start decoder for " << path << ": " << error << '\n';
        audio.close();
        return false;
    }

    uint64_t requestId = 0;
    if (!decoder.load(path, requestId) ||
        !waitFor([&] {
            return audio.frames() > 0 && audio.ringAvailableBlocks() > 0;
        }, 2000)) {
        std::cerr << "Could not stream fixture " << path << '\n';
        decoder.stop();
        audio.close();
        return false;
    }

    bool passed = audio.play() &&
        waitFor([&] { return audio.position() > 0; }, 500);
    audio.pause();
    SDL_Delay(30);
    const uint64_t frames = audio.frames();
    const uint64_t loopIn = frames / 4;
    const uint64_t loopOut = frames / 2;
    if (passed &&
        (!audio.seek(frames / 3, true) ||
         !waitFor([&] { return audio.position() > frames / 3; }, 1000))) {
        passed = false;
        std::cerr << "Streaming seek failed for " << path << '\n';
    }
    if (passed) {
        const uint64_t positionBeforeLoop = audio.position();
        if (!audio.setLoop(loopIn, loopOut, true) ||
            !waitFor([&] {
                const uint64_t position = audio.position();
                return position >= loopIn && position < loopOut;
            }, 1000) ||
            !waitFor([&] { return audio.position() < positionBeforeLoop; }, 1500)) {
            passed = false;
            std::cerr << "Streaming loop failed for " << path << '\n';
        }
    }
    decoder.stop();
    audio.close();
    if (!passed) {
        std::cerr << "Playback failed for " << path << '\n';
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
                      ("brickdjp-stream-" + std::to_string(stamp) + ".wav");
    const auto corruptPath = std::filesystem::temp_directory_path() /
        ("brickdjp-failed-load-" + std::to_string(stamp) + ".wav");
    if (!writeTestWav(path)) {
        std::cerr << "Could not create generated WAV fixture\n";
        return 1;
    }

    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        std::cerr << "SDL audio init failed: " << SDL_GetError() << '\n';
        std::filesystem::remove(path);
        return 1;
    }
    {
        std::ofstream corruptFile(corruptPath, std::ios::binary);
        corruptFile << "this is not a wave file";
        if (!corruptFile) {
            std::cerr << "Could not create failed-load fixture\n";
            std::filesystem::remove(path);
            SDL_Quit();
            return 1;
        }
    }

    int resultCode = 0;
    {
        brickdjp::AudioEngine audio;
        brickdjp::DecodeThread decoder(audio);
        std::string error;
        const bool audioOpened = audio.open(error);
        if (!audioOpened || !decoder.start(error)) {
            std::cerr << error << '\n';
            resultCode = 1;
            if (audioOpened) audio.close();
        } else {
            uint64_t requestId = 0;
            if (!decoder.load(path, requestId)) {
                std::cerr << "Could not queue generated WAV\n";
                resultCode = 1;
            } else if (!waitFor([&] {
                           return audio.frames() == 4ULL * 48000ULL &&
                                  audio.ringAvailableBlocks() > 0;
                       }, 2000)) {
                std::cerr << "Decode thread did not prefill the stream\n";
                resultCode = 1;
            } else if (audio.ringAvailableBlocks() > brickdjp::kAudioRingBlocks) {
                std::cerr << "Audio ring exceeded its fixed capacity\n";
                resultCode = 1;
            } else {
                brickdjp::TrackLoadResult initialResult;
                if (!waitFor([&] { return decoder.takeResult(initialResult); }, 1000) ||
                    initialResult.requestId != requestId ||
                    !initialResult.error.empty()) {
                    std::cerr << "Initial track load did not complete successfully\n";
                    resultCode = 1;
                }
            }
            if (resultCode == 0) {
                const uint64_t activeGeneration = audio.generation();
                const uint64_t positionBeforeFailure = audio.position();
                uint64_t failedRequestId = 0;
                brickdjp::TrackLoadResult failedResult;
                if (!audio.play() ||
                    !waitFor([&] { return audio.position() > positionBeforeFailure; }, 500) ||
                    !decoder.load(corruptPath, failedRequestId) ||
                    !waitFor([&] {
                        if (!decoder.takeResult(failedResult)) return false;
                        return failedResult.requestId == failedRequestId;
                    }, 1000) ||
                    failedResult.error.empty() ||
                    audio.generation() != activeGeneration ||
                    !waitFor([&] {
                        return audio.position() > positionBeforeFailure + 2400;
                    }, 500) ||
                    !audio.playing()) {
                    std::cerr << "A failed load interrupted the active track\n";
                    resultCode = 1;
                }
                audio.pause();
                const uint64_t generationBeforeReset = audio.generation();
                if (resultCode == 0 &&
                    (!audio.seek(0, false) ||
                     !waitFor([&] {
                         return audio.generation() != generationBeforeReset &&
                                audio.position() == 0 &&
                                audio.ringAvailableBlocks() > 0;
                     }, 1000))) {
                    std::cerr << "Could not restore the streaming test position\n";
                    resultCode = 1;
                }
            }
            if (resultCode == 0) {
                std::array<uint64_t, brickdjp::kWarmTargetCount> warmTargets;
                warmTargets.fill(UINT64_MAX);
                warmTargets[0] = audio.frames() / 2;
                decoder.setWarmTargets(warmTargets);
                if (!waitFor([&] {
                        return audio.warmCacheContains(audio.frames() / 2);
                    }, 2000)) {
                    std::cerr << "Cue warm buffer was not prepared"
                              << " (queued=" << audio.ringAvailableBlocks()
                              << ", ended=" << audio.streamEnded(audio.generation())
                              << ", position=" << audio.position()
                              << ", generation=" << audio.generation() << ")\n";
                    resultCode = 1;
                }
            }

            if (resultCode == 0) {
                const bool playbackStarted = audio.play();
                if (!playbackStarted || !waitFor([&] { return audio.position() > 0; }, 500)) {
                    std::cerr << "Audio callback did not consume decoded frames"
                              << " (play=" << playbackStarted
                              << ", position=" << audio.position()
                              << ", playing=" << audio.playing()
                              << ", queued=" << audio.ringAvailableBlocks()
                              << ", underruns=" << audio.underrunCount() << ")\n";
                    resultCode = 1;
                }
            }

            if (resultCode == 0) {
                audio.pause();
                SDL_Delay(30);
                const uint64_t warmHits = audio.warmHitCount();
                const auto seekStarted = std::chrono::steady_clock::now();
                if (!audio.seek(audio.frames() / 2, true) ||
                    !waitFor([&] {
                        return audio.position() > audio.frames() / 2 &&
                               audio.warmHitCount() > warmHits;
                    }, 1000)) {
                    std::cerr << "Seek did not hit the prepared warm cache\n";
                    resultCode = 1;
                } else if (std::chrono::steady_clock::now() - seekStarted >
                           std::chrono::milliseconds(20)) {
                    std::cerr << "Warm-cached seek exceeded 20 ms\n";
                    resultCode = 1;
                } else if (audio.warmPlaybackEnd() <= audio.frames() / 2) {
                    std::cerr << "Warm cache did not cover playback after the cue\n";
                    resultCode = 1;
                } else {
                    audio.pause();
                    SDL_Delay(20);
                }
                if (resultCode == 0 &&
                    (!audio.setLoop(24000, 48000, true) ||
                     !audio.seek(48000 - 1024, true) ||
                           !waitFor([&] {
                               const uint64_t position = audio.position();
                               return position >= 24000 && position < 48000;
                           }, 1000) ||
                     !waitFor([&] { return audio.position() < 26048; }, 1000))) {
                    std::cerr << "Decode thread did not maintain the requested loop range"
                              << " (position=" << audio.position()
                              << ", loop=" << audio.loopIn() << '-' << audio.loopOut()
                              << ", generation=" << audio.generation()
                              << ", queued=" << audio.ringAvailableBlocks()
                              << ", ended=" << audio.streamEnded(audio.generation())
                              << ", underruns=" << audio.underrunCount() << ")\n";
                    resultCode = 1;
                }
            }

            if (resultCode == 0) {
                audio.pause();
                SDL_Delay(30);
                if (!audio.setLoop(0, 0, false)) {
                    std::cerr << "Could not disable the test loop\n";
                    resultCode = 1;
                } else {
                    audio.pause();
                    SDL_Delay(30);
                    if (!audio.setRate(1.0f, true, 1.05f) ||
                        !waitFor([&] {
                            return audio.masterTempoEnabled() &&
                                   std::abs(audio.tempoRate() - 1.05f) < 0.0001f;
                        }, 500)) {
                        std::cerr << "Master Tempo mode did not activate\n";
                        resultCode = 1;
                    }
                }
            }

            if (resultCode == 0) {
                const uint64_t cueFrame = audio.frames() / 2;
                if (!waitFor([&] { return audio.warmCacheContains(cueFrame); }, 2000)) {
                    std::cerr << "Master Tempo cue buffer was not prepared\n";
                    resultCode = 1;
                } else {
                    const uint64_t warmHits = audio.warmHitCount();
                    const auto seekStarted = std::chrono::steady_clock::now();
                    if (!audio.seek(cueFrame, true) ||
                        !waitFor([&] {
                            return audio.position() > cueFrame &&
                                   audio.warmHitCount() > warmHits;
                        }, 1000)) {
                        std::cerr << "Master Tempo seek missed its prepared cue buffer\n";
                        resultCode = 1;
                    } else if (std::chrono::steady_clock::now() - seekStarted >
                               std::chrono::milliseconds(20)) {
                        std::cerr << "Master Tempo warm seek exceeded 20 ms\n";
                        resultCode = 1;
                    }
                }
            }

            if (resultCode == 0) {
                const uint64_t seekFrame = audio.frames() / 8;
                if (!audio.seek(seekFrame, true) ||
                    !waitFor([&] {
                        const uint64_t position = audio.position();
                        return position >= seekFrame &&
                               position < seekFrame + 20000;
                    }, 1500) ||
                    !waitFor([&] { return audio.position() > seekFrame + 1024; }, 1500)) {
                    std::cerr << "Master Tempo decode-ahead playback did not resume\n";
                    resultCode = 1;
                } else {
                    const uint64_t measuredStart = audio.position();
                    const auto started = std::chrono::steady_clock::now();
                    SDL_Delay(200);
                    const double elapsedMilliseconds =
                        std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - started).count();
                    const double expectedFrames = elapsedMilliseconds * 48.0 * 1.05;
                    const double actualFrames = static_cast<double>(
                        audio.position() - measuredStart);
                    if (std::abs(actualFrames - expectedFrames) >
                        expectedFrames * 0.2 + 512.0) {
                        std::cerr << "Master Tempo playback position did not track its tempo rate"
                                  << " (actual=" << actualFrames
                                  << ", expected=" << expectedFrames
                                  << ", elapsed_ms=" << elapsedMilliseconds << ")\n";
                        resultCode = 1;
                    }
                }
            }

            decoder.stop();
            audio.close();
        }
    }

    std::error_code removeError;
    std::filesystem::remove(path, removeError);
    if (removeError) {
        std::cerr << "Could not remove WAV fixture: " << removeError.message() << '\n';
        return 1;
    }
    std::filesystem::remove(corruptPath, removeError);
    if (removeError) {
        std::cerr << "Could not remove failed-load fixture: " << removeError.message() << '\n';
        return 1;
    }
    for (int i = 1; i < argc; ++i) {
        if (!verifyStreamingFile(argv[i])) return 1;
    }
    SDL_Quit();
    return resultCode;
}
