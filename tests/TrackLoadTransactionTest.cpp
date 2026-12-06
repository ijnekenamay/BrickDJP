// Loading is transactional: a rejected file changes nothing, a good file replaces
// everything at once. Covers faststart / moov-last AAC-LC, HE-AAC and ALAC.
#include "core/AppState.h"
#include "core/TrackLoader.h"
#include "core/CueStore.h"

#include <SDL.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using brickdjp::AppState;

namespace {

int failures = 0;

void check(bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
}

std::vector<uint8_t> readAll(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)),
                                std::istreambuf_iterator<char>());
}

void writeAll(const fs::path& path, const std::vector<uint8_t>& data) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
}

uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

void putBe32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
}

// Moves moov in front of mdat and shifts every stco chunk offset by the moov size.
bool makeFaststart(const fs::path& source, const fs::path& target) {
    const std::vector<uint8_t> in = readAll(source);
    std::size_t pos = 0;
    std::size_t ftypEnd = 0, moovStart = 0, moovEnd = 0;
    while (pos + 8 <= in.size()) {
        const uint32_t size = be32(&in[pos]);
        if (size < 8 || pos + size > in.size()) return false;
        const std::string type(reinterpret_cast<const char*>(&in[pos + 4]), 4);
        if (type == "ftyp") ftypEnd = pos + size;
        if (type == "moov") { moovStart = pos; moovEnd = pos + size; }
        pos += size;
    }
    if (ftypEnd == 0 || moovEnd == 0 || moovStart < ftypEnd) return false;
    std::vector<uint8_t> moov(in.begin() + moovStart, in.begin() + moovEnd);
    const uint32_t shift = static_cast<uint32_t>(moov.size());
    for (std::size_t i = 4; i + 16 <= moov.size(); ++i) {
        if (moov[i] == 's' && moov[i + 1] == 't' && moov[i + 2] == 'c' && moov[i + 3] == 'o') {
            const uint32_t count = be32(&moov[i + 8]);
            if (i + 12 + std::size_t(count) * 4 > moov.size()) return false;
            for (uint32_t n = 0; n < count; ++n) {
                uint8_t* entry = &moov[i + 12 + std::size_t(n) * 4];
                putBe32(entry, be32(entry) + shift);
            }
        }
    }
    std::vector<uint8_t> out(in.begin(), in.begin() + ftypEnd);
    out.insert(out.end(), moov.begin(), moov.end());
    out.insert(out.end(), in.begin() + ftypEnd, in.begin() + moovStart);
    writeAll(target, out);
    return true;
}

void pump(AppState& app, int milliseconds) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    while (std::chrono::steady_clock::now() < end) {
        brickdjp::updateTrackLoader(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// Returns true when the request was accepted and the load committed.
bool loadAndWait(AppState& app, const fs::path& path) {
    app.loadFailure.clear();
    if (!brickdjp::loadTrack(app, path)) return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (app.pendingLoadRequestId != 0 && std::chrono::steady_clock::now() < deadline) {
        brickdjp::updateTrackLoader(app);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return app.pendingLoadRequestId == 0 && app.loadFailure.empty();
}

struct Snapshot {
    std::string name;
    fs::path path;
    uint64_t frames, generation, trackGeneration, cue;
    double bpm;
    std::size_t waveform;
    bool operator==(const Snapshot& o) const {
        return name == o.name && path == o.path && frames == o.frames &&
               generation == o.generation && trackGeneration == o.trackGeneration &&
               cue == o.cue && bpm == o.bpm && waveform == o.waveform;
    }
};

Snapshot snap(const AppState& app) {
    return {app.trackName, app.trackPath, app.audio.frames(), app.audio.generation(),
            app.audio.trackGeneration(), app.cuePosition, app.bpm, app.waveform.size()};
}

void expectRejected(AppState& app, const fs::path& path, const std::string& reason,
                    const std::string& label) {
    const Snapshot before = snap(app);
    const uint64_t positionBefore = app.audio.position();
    const bool ok = loadAndWait(app, path);
    check(!ok, label + ": load must fail");
    check(app.loadFailure == reason,
          label + ": reason \"" + app.loadFailure + "\" expected \"" + reason + "\"");
    check(app.loadFailureUntilMs != 0, label + ": failure notice timer set");
    check(snap(app) == before, label + ": state changed by a failed load");
    check(app.pendingLoadRequestId == 0, label + ": pending request cleared");
    check(app.audio.playing(), label + ": playback must continue");
    pump(app, 200);
    check(app.audio.position() != positionBefore, label + ": position must keep advancing");
    check(snap(app) == before, label + ": state changed after failed load settled");
}

void expectPlayable(AppState& app, const fs::path& path, const std::string& label) {
    check(loadAndWait(app, path), label + ": load failed: " + app.loadFailure);
    check(app.trackName == path.stem().u8string(), label + ": title");
    check(app.audio.frames() > 48000, label + ": frames");
    if (app.audio.frames() <= 48000) return;
    check(app.audio.play(), label + ": play");
    pump(app, 300);
    check(app.audio.position() > 0, label + ": position advances");
    const uint64_t target = app.audio.frames() / 2;
    check(app.audio.seek(target, true), label + ": seek");
    pump(app, 300);
    check(app.audio.position() >= target, label + ": position after seek");
    const uint64_t in = target - 24000;
    const uint64_t out = target + 12000;
    check(app.audio.setLoop(in, out, true), label + ": loop");
    check(app.audio.seek(out - 4096, true), label + ": seek into loop end");
    pump(app, 400);
    check(app.audio.position() >= in && app.audio.position() <= out + 4096,
          label + ": playback stays inside loop");
    check(app.audio.setLoop(0, 0, false), label + ": loop off");
    app.audio.pause();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const fs::path dir = argv[1];
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 0);
    if (SDL_Init(SDL_INIT_AUDIO) != 0) return 2;

    const fs::path mp3 = dir / "tone.mp3";
    const fs::path moovLast = dir / "tone.m4a";
    const fs::path faststart = dir / "tone_fast.m4a";
    const fs::path he = dir / "tone_he.m4a";
    const fs::path alac = dir / "alac.m4a";
    const fs::path noMoov = dir / "no_moov.m4a";
    const fs::path garbage = dir / "garbage.m4a";
    const fs::path empty = dir / "empty.m4a";

    check(makeFaststart(moovLast, faststart), "faststart fixture generation");
    {
        std::vector<uint8_t> data = readAll(moovLast);
        data.resize(std::min<std::size_t>(data.size(), 2048));
        writeAll(noMoov, data);
        std::vector<uint8_t> junk(4096);
        for (std::size_t i = 0; i < junk.size(); ++i) junk[i] = uint8_t(i * 131 + 7);
        writeAll(garbage, junk);
        writeAll(empty, {});
    }

    {
        AppState app;
        std::string error;
        if (!app.audio.open(error) || !app.decoder.start(error)) {
            std::cerr << "setup failed: " << error << '\n';
            return 2;
        }

        check(loadAndWait(app, mp3), "initial MP3 load: " + app.loadFailure);
        check(app.audio.play(), "play MP3");
        pump(app, 300);
        app.cuePosition = 1234;

        expectRejected(app, alac, "M4A: UNSUPPORTED CODEC", "ALAC");
        expectRejected(app, noMoov, "M4A: NO MOOV", "moov missing");
        expectRejected(app, garbage, "AAC: NO FRAMES", "garbage");
        expectRejected(app, empty, "M4A: FILE TOO SMALL", "empty file");
        expectRejected(app, dir / "does_not_exist.m4a", "M4A: CANNOT OPEN FILE", "missing file");

        expectPlayable(app, moovLast, "AAC-LC moov last");
        expectPlayable(app, faststart, "AAC-LC faststart");
        expectPlayable(app, he, "HE-AAC");

        // After switching to an M4A track a rejected file must again leave it intact.
        check(app.audio.play(), "play before ALAC rejection");
        pump(app, 100);
        expectRejected(app, alac, "M4A: UNSUPPORTED CODEC", "ALAC after M4A");

        const auto temporary = fs::temp_directory_path() /
            ("brickdjp-cue-recovery-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(temporary);
        const auto blocker = temporary / "blocked";
        { std::ofstream file(blocker); file << "not a directory"; }
        app.cueCacheDirectory = blocker / "cues";
        const fs::path firstTrack = app.trackPath;
        app.hotCues[7] = 1234;
        app.cuesDirty = true;
        brickdjp::flushCues(app);
        check(app.cueSaveFailed && app.pendingCueSaves.size() == 1,
              "failed cue write remains pending");
        check(loadAndWait(app, mp3), "switch track with pending cue save");
        check(app.trackPath != firstTrack && app.cueSaveFailed &&
              app.pendingCueSaves.size() == 1, "failed save survives track switch");
        fs::remove(blocker);
        fs::create_directories(blocker);
        brickdjp::retryCueSaves(app, app.cueRetryAtMs - 1);
        check(app.cueSaveFailed, "failure remains visible before retry");
        brickdjp::retryCueSaves(app, app.cueRetryAtMs);
        brickdjp::CueRecord recovered;
        check(!app.cueSaveFailed && app.pendingCueSaves.empty() &&
              brickdjp::readCueRecord(brickdjp::cueCachePath(app.cueCacheDirectory, firstTrack),
                                      recovered) && recovered.hotCues[7] == 1234,
              "retry saves original track after recovery");

        brickdjp::SessionState legacy;
        std::string sessionError;
        check(brickdjp::loadSessionState(argv[2], legacy, sessionError) &&
              legacy.sourceVersion == 1, "load real v1 session fixture");
        legacy.trackPath = app.trackPath;
        brickdjp::migrateLegacySessionCues(app, legacy);
        brickdjp::CueRecord migrated;
        check(app.hotCues == legacy.hotCues && app.loopIn == 1000 && app.loopOut == 5000 &&
              app.loopStage == brickdjp::LoopStage::Active &&
              brickdjp::readCueRecord(brickdjp::cueCachePath(app.cueCacheDirectory, app.trackPath),
                                      migrated) && migrated.hotCues == legacy.hotCues,
              "legacy session restores and migrates eight cues and loop");
        fs::remove_all(temporary);
        app.decoder.stop();
        app.audio.close();
    }
    SDL_Quit();
    if (failures == 0) std::cout << "track load transaction tests passed\n";
    return failures == 0 ? 0 : 1;
}
