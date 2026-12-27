#include "core/TrackLoader.h"
#include "input/Input.h"

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <thread>
#include <vector>

namespace brickdjp {
struct AudioEngineTestAccess {
    static void render(AudioEngine& audio, int16_t* output, std::size_t frames) {
        audio.render(reinterpret_cast<Uint8*>(output),
                     static_cast<int>(frames * 2 * sizeof(int16_t)));
    }
};
}

namespace {
using namespace brickdjp;
namespace fs = std::filesystem;
int failures = 0;

void check(bool value, const std::string& message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

bool waitFor(const std::function<bool()>& ready) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < end) {
        if (ready()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return ready();
}

void put16(std::ofstream& file, uint16_t value) {
    file.put(static_cast<char>(value));
    file.put(static_cast<char>(value >> 8));
}
void put32(std::ofstream& file, uint32_t value) {
    put16(file, static_cast<uint16_t>(value));
    put16(file, static_cast<uint16_t>(value >> 16));
}

bool createTrack(const fs::path& path) {
    constexpr uint32_t frames = 192000;
    std::ofstream file(path, std::ios::binary);
    file.write("RIFF", 4); put32(file, 36 + frames * 4);
    file.write("WAVEfmt ", 8); put32(file, 16); put16(file, 1); put16(file, 2);
    put32(file, 48000); put32(file, 192000); put16(file, 4); put16(file, 16);
    file.write("data", 4); put32(file, frames * 4);
    for (uint32_t i = 0; i < frames; ++i) {
        const auto sample = static_cast<uint16_t>(static_cast<int16_t>(
            i < 72000 ? -12000 : 12000));
        put16(file, sample); put16(file, sample);
    }
    return static_cast<bool>(file);
}

void processCommands(AppState& app) {
    int16_t dummy[2]{};
    AudioEngineTestAccess::render(app.audio, dummy, 0);
}

bool readyAudio(AppState& app) {
    return waitFor([&] { return app.audio.ringAvailableBlocks() >= 3; });
}

bool seekAndPrime(AppState& app, uint64_t position, int16_t& lastSample) {
    if (!app.audio.seek(position, true)) return false;
    processCommands(app);
    if (!readyAudio(app)) return false;
    std::vector<int16_t> samples(256 * 2);
    AudioEngineTestAccess::render(app.audio, samples.data(), 256);
    lastSample = samples.back();
    return samples.back() > 9000;
}

void testJumps(AppState& app, bool master) {
    const auto mode = master ? "MT ON" : "MT OFF";
    for (bool hotCue : {true, false}) {
        const std::string label = std::string(mode) + (hotCue ? " hot cue" : " beat jump");
        int16_t before = 0;
        const bool primed = seekAndPrime(app, 80000, before);
        check(primed, label + ": prime positive audio, last=" + std::to_string(before));
        if (hotCue) {
            app.hotCues[0] = 48000;
            SDL_ControllerAxisEvent axis{};
            axis.axis = SDL_CONTROLLER_AXIS_TRIGGERLEFT;
            axis.value = 20000;
            handleControllerAxis(app, axis);
            const auto printedA = kSwapAB ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
            handleControllerButton(app, printedA, true);
        } else {
            app.beatJumpIndex = 0;
            handleControllerButton(app, SDL_CONTROLLER_BUTTON_DPAD_LEFT, true);
        }
        processCommands(app);
        check(app.audio.requestedFrame() < 72000, label + ": jump reached target");
        check(readyAudio(app), label + ": decoded output ready");
        std::vector<int16_t> samples(160 * 2);
        AudioEngineTestAccess::render(app.audio, samples.data(), 160);
        int previous = before;
        int maximum = 0;
        for (std::size_t i = 0; i < 160; ++i) {
            maximum = std::max(maximum, std::abs(int(samples[i * 2]) - previous));
            previous = samples[i * 2];
        }
        check(samples.back() < -9000, label + ": negative target actually rendered, last=" + std::to_string(samples.back()));
        check(maximum <= 512, label + ": maximum adjacent step " + std::to_string(maximum));
        resetInputState(app);
    }
}

void testLoop(AppState& app, bool master) {
    const std::string label = master ? "MT ON loop" : "MT OFF loop";
    check(app.audio.setLoop(48000, 96000, true), label + ": set loop");
    check(app.audio.seek(95000, true), label + ": seek near OUT");
    processCommands(app);
    check(readyAudio(app), label + ": decoded loop ready");
    uint64_t previousPosition = 0;
    int previousSample = 0;
    bool wrapped = false;
    int boundaryStep = 0;
    for (int i = 0; i < 1800; ++i) {
        int16_t sample[2]{};
        AudioEngineTestAccess::render(app.audio, sample, 1);
        const uint64_t position = app.audio.position();
        if (previousPosition > 95000 && position < 49000) {
            wrapped = true;
            boundaryStep = std::abs(int(sample[0]) - previousSample);
            break;
        }
        previousPosition = position;
        previousSample = sample[0];
    }
    check(wrapped, label + ": actually crossed OUT to IN; final position " +
          std::to_string(previousPosition) + ", underruns " +
          std::to_string(app.audio.underrunCount()));
    check(boundaryStep <= 512, label + ": boundary step " + std::to_string(boundaryStep));
    check(app.audio.setLoop(0, 0, false), label + ": exit loop");
    processCommands(app);
}

void testMode(const fs::path& track, bool master) {
    AppState app;
    std::string error;
    if (!app.decoder.start(error) || !loadTrack(app, track)) {
        check(false, "start decoder: " + error);
        return;
    }
    check(waitFor([&] {
        updateTrackLoader(app);
        return app.pendingLoadRequestId == 0;
    }) && app.loadFailure.empty(), "load test WAV");
    app.bpmModel.load(120, 0);
    app.bpm = 120;
    app.quantize = false;
    app.masterTempo = master;
    check(app.audio.setRate(master ? 1.0f : 1.05f, master, 1.05f), "set tempo mode");
    processCommands(app);
    testJumps(app, master);
    testLoop(app, master);
    app.decoder.stop();
}
}

int main() {
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) return 2;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path track = fs::temp_directory_path() /
        ("brickdjp-boundary-" + std::to_string(stamp) + ".wav");
    if (!createTrack(track)) {
        std::cerr << "Could not create boundary fixture\n";
        return 2;
    }
    testMode(track, false);
    testMode(track, true);
    std::error_code ec;
    fs::remove(track, ec);
    SDL_Quit();
    return failures == 0 ? 0 : 1;
}
