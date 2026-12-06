#include "audio/AudioFade.h"
#include "core/CueStore.h"
#include "input/DeckControl.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace brickdjp;

namespace {

int failures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

void testLoopCycle() {
    LoopStateView state;
    LoopCycleOutcome out = cycleLoop(state, 48000, 480000);
    check(out.apply && out.stage == LoopStage::InSet && out.loopIn == 48000,
          "loop first tap sets IN");
    check(!out.active, "IN alone is not active");

    state = {out.loopIn, out.loopOut, out.stage};
    out = cycleLoop(state, 96000, 480000);
    check(out.apply && out.stage == LoopStage::Active && out.loopOut == 96000,
          "loop second tap sets OUT and starts");
    check(out.active, "OUT starts the loop");

    state = {out.loopIn, out.loopOut, out.stage};
    out = cycleLoop(state, 100000, 480000);
    check(out.apply && out.stage == LoopStage::Exited && !out.active,
          "third tap exits the loop");

    state = {out.loopIn, out.loopOut, out.stage};
    out = cycleLoop(state, 120000, 480000);
    check(out.apply && out.stage == LoopStage::Active && out.active,
          "fourth tap reloops");

    state = {1000, 0, LoopStage::InSet};
    out = cycleLoop(state, 500, 480000);
    check(out.apply && out.stage == LoopStage::InSet && out.loopOut == 0,
          "OUT before IN is rejected");

    state = {0, 0, LoopStage::None};
    out = cycleLoop(state, 100, 0);
    check(!out.apply, "no track: loop tap is ignored");
}

void testLoopLength() {
    LoopStateView state{48000, 96000, LoopStage::Active};
    LoopLengthOutcome out = adjustLoopLength(state, true, 48000, 480000, 24000.0, true);
    check(out.status == LoopLengthOutcome::Status::Applied, "x2 available with BPM");
    check(out.loopOut - out.loopIn == 96000, "x2 doubles loop length");
    state = {out.loopIn, out.loopOut, out.stage};
    out = adjustLoopLength(state, true, 48000, 480000, 24000.0, false);
    check(out.loopOut - out.loopIn == 48000, "div2 halves loop length");

    state = {48000, 96000, LoopStage::Active};
    out = adjustLoopLength(state, false, 48000, 480000, 24000.0, true);
    check(out.status == LoopLengthOutcome::Status::NeedBpm,
          "loop length needs BPM");
    check(out.loopIn == 48000 && out.loopOut == 96000,
          "BPM unset leaves manual loop unchanged");

    state = {0, 0, LoopStage::None};
    out = adjustLoopLength(state, true, 48000, 480000, 24000.0, true);
    check(out.status == LoopLengthOutcome::Status::Applied && out.beatLoopStarted,
          "BPM set starts a 4-beat Beat Loop");
    check(out.loopOut - out.loopIn == 96000, "Beat Loop is four beats long");
}

void testCueStore(const std::filesystem::path& directory) {
    const auto track = directory / "track.wav";
    {
        std::ofstream file(track, std::ios::binary);
        file << "fake audio";
    }
    const auto cache = cueCachePath(directory / "cache", track);
    CueRecord expected;
    expected.saved = true;
    expected.hotCues = {{100, -1, 300, 400, 500, 600, 700, 800}};
    expected.loopIn = 1000;
    expected.loopOut = 9000;
    expected.loopStage = LoopStage::Active;

    std::string error;
    check(writeCueRecord(cache, expected, error), "cue cache write");
    CueRecord loaded;
    check(readCueRecord(cache, loaded), "cue cache read");
    check(loaded.hotCues == expected.hotCues, "hot cues survive cache round trip");
    check(loaded.loopIn == expected.loopIn && loaded.loopOut == expected.loopOut,
          "loop range survives cache round trip");
    check(loaded.loopStage == expected.loopStage, "loop stage survives cache round trip");

    {
        std::ofstream file(cache, std::ios::binary | std::ios::trunc);
        file << "corrupt";
    }
    CueRecord rejected;
    check(!readCueRecord(cache, rejected), "corrupt cue cache is rejected");
    check(rejected.hotCues[0] == -1 && rejected.loopStage == LoopStage::None,
          "corrupt cue cache reads as unset");

    // Wrong version with a valid magic and checksum must also be rejected.
    check(writeCueRecord(cache, expected, error), "cue cache rewrite");
    {
        std::fstream file(cache, std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(4);
        const char wrongVersion[4] = {9, 0, 0, 0};
        file.write(wrongVersion, 4);
    }
    check(!readCueRecord(cache, rejected), "wrong-version cue cache is rejected");

    check(writeCueRecord(cache, expected, error), "cue cache rewrite after version test");
    {
        std::error_code ec;
        std::filesystem::resize_file(cache, 20, ec);
    }
    check(!readCueRecord(cache, rejected), "truncated cue cache is rejected");
}

void testFade() {
    check(loopBoundaryGain(48000.0, 48000, 96000, true) == 0.0f,
          "loop IN starts at silence");
    check(loopBoundaryGain(95999.0, 48000, 96000, true) < 0.02f,
          "loop OUT fades to silence");
    check(loopBoundaryGain(70000.0, 48000, 96000, true) == 1.0f,
          "loop middle is untouched");
    check(seekFadeInGain(kMicroFadeFrames) == 0.0f && seekFadeInGain(0) == 1.0f,
          "seek fade is 2 ms");
}

} // namespace

int main() {
    testLoopCycle();
    testLoopLength();
    testFade();

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory = std::filesystem::temp_directory_path() /
        ("brickdjp-cue-test-" + std::to_string(stamp));
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        std::cerr << "Could not create cue test directory: " << ec.message() << '\n';
        return 1;
    }
    testCueStore(directory);
    std::filesystem::remove_all(directory, ec);

    if (failures == 0) std::puts("deck feature tests passed");
    return failures == 0 ? 0 : 1;
}
