#include "core/audio/AudioEngine.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using djplayer::audio::AudioEngine;
using djplayer::domain::DeckCommand;
using djplayer::domain::PlayState;

const char* gTestName = "startup";

void expect(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "audio_engine test failed: %s\n", gTestName);
        std::abort();
    }
}

void testInitialSilenceAndSnapshot() {
    gTestName = "Initial silence and snapshot";
    AudioEngine engine;
    const std::size_t frames = 256;
    std::vector<float> out(frames * 2, 123.0f);

    engine.render(out.data(), frames);

    // Initial state is Empty, so rendered audio must be zeroed out
    for (std::size_t i = 0; i < frames * 2; ++i) {
        expect(out[i] == 0.0f);
    }

    auto snap = engine.readSnapshot();
    expect(snap.play_state == PlayState::Empty);
    expect(snap.current_frame == 0.0);
}

void testPlaybackAndFade() {
    gTestName = "Playback fade-in and fade-out";
    AudioEngine engine;

    // Load track: 10 seconds @ 48kHz
    expect(engine.enqueueCommand(DeckCommand::loadTrack(48'000 * 10, 48'000, 0)));

    // Fill ring buffer with DC 1.0f
    constexpr std::size_t kFillFrames = 48'000;
    std::vector<float> pcm(kFillFrames * 2, 1.0f);
    expect(engine.writePcm(pcm.data(), kFillFrames) == kFillFrames);

    // Render before PLAY -> silence
    const std::size_t frames = 256;
    std::vector<float> out(frames * 2, 0.0f);
    engine.render(out.data(), frames);
    expect(out[0] == 0.0f);

    // Enqueue PLAY
    expect(engine.enqueueCommand(DeckCommand::playPause()));

    // First render after PLAY: should start fading in
    engine.render(out.data(), frames);

    // First sample should start near zero, then rise up
    expect(out[0] >= 0.0f);
    // At sample 96, fade-in is complete (around -6dB = ~0.5f)
    expect(out[96 * 2] > 0.45f && out[96 * 2] < 0.55f);

    auto snap = engine.readSnapshot();
    expect(snap.play_state == PlayState::Playing);
    expect(snap.current_frame > 0.0);

    // Enqueue PAUSE
    expect(engine.enqueueCommand(DeckCommand::playPause()));

    // Render should fade out
    engine.render(out.data(), frames);

    // Render again -> must be complete silence
    engine.render(out.data(), frames);
    for (std::size_t i = 0; i < frames * 2; ++i) {
        expect(out[i] == 0.0f);
    }

    snap = engine.readSnapshot();
    expect(snap.play_state == PlayState::Paused);
}

void testOutputGain() {
    gTestName = "Output gain adjustment";
    AudioEngine engine;
    engine.enqueueCommand(DeckCommand::loadTrack(48'000 * 10, 48'000, 0));
    engine.enqueueCommand(DeckCommand::playPause());

    std::vector<float> pcm(48'000 * 2, 1.0f);
    engine.writePcm(pcm.data(), 48'000);

    // 0 dB gain -> linear 1.0f
    engine.setOutputGainDb(0.0f);

    const std::size_t frames = 256;
    std::vector<float> out(frames * 2, 0.0f);

    // Render enough to finish fade-in (96 samples)
    engine.render(out.data(), frames);
    // After fade-in at 0 dB, sample value should be 1.0f
    expect(std::abs(out[200 * 2] - 1.0f) < 1e-4f);

    // -6 dB gain -> linear ~0.501187f
    engine.setOutputGainDb(-6.0f);
    engine.render(out.data(), frames);
    expect(std::abs(out[100 * 2] - 0.501187f) < 1e-3f);
}

void testPitchBendAndSpeed() {
    gTestName = "Playback rate under pitch bend";
    AudioEngine engine;
    engine.enqueueCommand(DeckCommand::loadTrack(48'000 * 10, 48'000, 0));
    engine.enqueueCommand(DeckCommand::playPause());
    engine.enqueueCommand(DeckCommand::pitchBend(1.0f));  // +8% speed

    std::vector<float> pcm(48'000 * 2, 0.5f);
    engine.writePcm(pcm.data(), 48'000);

    const std::size_t frames = 1000;
    std::vector<float> out(frames * 2, 0.0f);
    engine.render(out.data(), frames);

    auto snap = engine.readSnapshot();
    expect(snap.play_state == PlayState::Playing);
    expect(std::abs(snap.effective_rate - 1.08) < 1e-5);
}

}  // namespace

int main() {
    testInitialSilenceAndSnapshot();
    testPlaybackAndFade();
    testOutputGain();
    testPitchBendAndSpeed();

    std::printf("audio_engine_tests passed\n");
    return 0;
}
