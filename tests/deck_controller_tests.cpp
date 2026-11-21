#include "core/domain/DeckController.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

using djplayer::domain::CueSamplerState;
using djplayer::domain::DeckController;
using djplayer::domain::PlayState;
using djplayer::domain::TempoRange;

const char* gTestName = "startup";

void expect(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "deck_controller test failed: %s\n", gTestName);
        std::abort();
    }
}

void testInitialStateAndLoad() {
    gTestName = "Initial state and Load";
    DeckController deck;
    expect(deck.playState() == PlayState::Empty);
    expect(!deck.isPlaying());
    expect(!deck.isPaused());

    // 60 seconds at 48kHz
    constexpr std::uint64_t kTotalFrames = 48'000 * 60;
    deck.loadTrack(kTotalFrames, 48'000, 0);

    expect(deck.playState() == PlayState::Ready);
    expect(deck.currentFrame() == 0.0);
    expect(deck.totalFrames() == kTotalFrames);
    expect(deck.cueFrame() == 0);
    expect(deck.isAtCue());

    auto snap = deck.snapshot();
    expect(snap.play_state == PlayState::Ready);
    expect(snap.elapsedSeconds() == 0.0);
    expect(snap.totalSeconds() == 60.0);
    expect(snap.remainSeconds() == 60.0);

    deck.unloadTrack();
    expect(deck.playState() == PlayState::Empty);
}

void testPlayPause() {
    gTestName = "Play / Pause playback";
    DeckController deck;
    constexpr std::uint64_t kTotalFrames = 48'000 * 60;
    deck.loadTrack(kTotalFrames, 48'000, 0);

    // Ready -> Play
    deck.pressPlay();
    expect(deck.playState() == PlayState::Playing);
    expect(deck.isPlaying());

    // Advance 1 second
    const double adv1 = deck.advanceFrames(48'000);
    expect(adv1 == 48'000.0);
    expect(deck.currentFrame() == 48'000.0);
    expect(!deck.isAtCue());

    // Play -> Pause
    deck.pressPlay();
    expect(deck.playState() == PlayState::Paused);
    expect(deck.isPaused());

    // In paused state, advanceFrames does not progress
    const double advPaused = deck.advanceFrames(48'000);
    expect(advPaused == 0.0);
    expect(deck.currentFrame() == 48'000.0);

    // Pause -> Play
    deck.pressPlay();
    expect(deck.isPlaying());
    deck.advanceFrames(48'000);
    expect(deck.currentFrame() == 96'000.0);
}

void testCueBasicAndRelocate() {
    gTestName = "CUE return and relocate";
    DeckController deck;
    constexpr std::uint64_t kTotalFrames = 48'000 * 60;
    deck.loadTrack(kTotalFrames, 48'000, 0);

    deck.pressPlay();
    deck.advanceFrames(48'000);
    expect(deck.currentFrame() == 48'000.0);

    // While playing, CUE returns to cue point (0) and stops (CueStandby)
    deck.pressCue();
    expect(deck.playState() == PlayState::CueStandby);
    expect(deck.currentFrame() == 0.0);
    expect(deck.isAtCue());

    // Play again, advance to frame 96000, pause
    deck.pressPlay();
    deck.advanceFrames(96'000);
    deck.pressPlay();  // Pause
    expect(deck.isPaused());
    expect(deck.currentFrame() == 96'000.0);

    // While paused, CUE sets new cue point to current position
    deck.pressCue();
    expect(deck.playState() == PlayState::CueStandby);
    expect(deck.cueFrame() == 96'000);
    expect(deck.currentFrame() == 96'000.0);
    expect(deck.isAtCue());

    // Play from new cue point, advance 48000 frames
    deck.pressPlay();
    deck.advanceFrames(48'000);
    expect(deck.currentFrame() == 144'000.0);

    // Press CUE returns to the relocated cue point (96000)
    deck.pressCue();
    expect(deck.playState() == PlayState::CueStandby);
    expect(deck.currentFrame() == 96'000.0);
    expect(deck.isAtCue());
}

void testCuePointSamplerAndLatch() {
    gTestName = "Cue Point Sampler and Play Latch";
    DeckController deck;
    constexpr std::uint64_t kTotalFrames = 48'000 * 60;
    deck.loadTrack(kTotalFrames, 48'000, 0);

    // 1. Sampler without latch: hold CUE to play, release to return
    deck.pressCue();  // Start sampler
    expect(deck.playState() == PlayState::Playing);
    expect(deck.snapshot().cue_sampler == CueSamplerState::Pressed);

    deck.advanceFrames(24'000);
    expect(deck.currentFrame() == 24'000.0);

    deck.releaseCue();  // Release sampler
    expect(deck.playState() == PlayState::CueStandby);
    expect(deck.currentFrame() == 0.0);  // Snapped back
    expect(deck.snapshot().cue_sampler == CueSamplerState::Inactive);

    // 2. Sampler with latch: hold CUE, press PLAY, release CUE -> stays playing!
    deck.pressCue();
    expect(deck.snapshot().cue_sampler == CueSamplerState::Pressed);
    deck.advanceFrames(24'000);

    deck.pressPlay();  // Latches playback
    expect(deck.snapshot().cue_sampler == CueSamplerState::Latched);
    expect(deck.playState() == PlayState::Playing);

    deck.releaseCue();  // Release CUE button
    expect(deck.playState() == PlayState::Playing);  // Still playing!
    expect(deck.currentFrame() == 24'000.0);
    expect(deck.snapshot().cue_sampler == CueSamplerState::Inactive);

    deck.advanceFrames(24'000);
    expect(deck.currentFrame() == 48'000.0);  // Continued playing
}

void testTrackEndBehavior() {
    gTestName = "Track End Behavior (Single mode)";
    DeckController deck;
    constexpr std::uint64_t kTotalFrames = 48'000;  // 1 second track
    deck.loadTrack(kTotalFrames, 48'000, 0);

    deck.pressPlay();
    deck.advanceFrames(50'000);  // Advance past end

    expect(deck.playState() == PlayState::StoppedAtEnd);
    expect(deck.currentFrame() == 48'000.0);
    expect(deck.snapshot().remainSeconds() == 0.0);

    // DEK-006: Pressing PLAY at track end restarts from cue point
    deck.pressPlay();
    expect(deck.playState() == PlayState::Playing);
    expect(deck.currentFrame() == 0.0);  // Restarted from cue
}

void testTempoControls() {
    gTestName = "Tempo controls, ranges, and reset";
    DeckController deck;
    deck.loadTrack(48'000 * 100, 48'000, 0);

    // Initial: +/- 6% range, step: 0.02%
    expect(deck.tempoRange() == TempoRange::Six);
    expect(deck.tempoStepSize() == 0.02);
    expect(deck.tempoPercent() == 0.0);
    expect(deck.effectivePlaybackRate() == 1.0);

    // Step up 1 step -> +0.02%
    deck.stepTempo(1);
    expect(std::abs(deck.tempoPercent() - 0.02) < 1e-6);
    expect(std::abs(deck.effectivePlaybackRate() - 1.0002) < 1e-6);

    // Step down 2 steps -> -0.02%
    deck.stepTempo(-2);
    expect(std::abs(deck.tempoPercent() - (-0.02)) < 1e-6);

    // Clamp at +/- 6%
    deck.setTempoPercent(10.0);
    expect(deck.tempoPercent() == 6.0);

    // Range cycling: 6 -> 10 -> 16 -> Wide -> 6
    deck.cycleTempoRange();
    expect(deck.tempoRange() == TempoRange::Ten);
    expect(deck.tempoStepSize() == 0.05);

    deck.cycleTempoRange();
    expect(deck.tempoRange() == TempoRange::Sixteen);
    expect(deck.tempoStepSize() == 0.05);

    deck.cycleTempoRange();
    expect(deck.tempoRange() == TempoRange::Wide);
    expect(deck.tempoStepSize() == 0.50);

    // Wide range -100% halts playback (TMP-002)
    deck.setTempoPercent(-100.0);
    expect(deck.effectivePlaybackRate() == 0.0);

    // Range transition clamp: from 50% in Wide down to +/- 6%
    deck.setTempoPercent(50.0);
    deck.cycleTempoRange();  // Wide -> Six
    expect(deck.tempoRange() == TempoRange::Six);
    expect(deck.tempoPercent() == 6.0);  // Clamped to 6% (TMP-006)

    // TEMPO RESET (TMP-003)
    deck.setTempoPercent(5.0);
    expect(deck.effectivePlaybackRate() == 1.05);
    deck.toggleTempoReset();
    expect(deck.isTempoReset());
    expect(deck.effectivePlaybackRate() == 1.0);  // Original tempo enforced
    deck.toggleTempoReset();
    expect(!deck.isTempoReset());
    expect(deck.effectivePlaybackRate() == 1.05);
}

void testPitchBend() {
    gTestName = "Pitch Bend (SPEC §7.6.2)";
    DeckController deck;
    deck.loadTrack(48'000 * 100, 48'000, 0);

    deck.setTempoPercent(0.0);
    expect(deck.effectivePlaybackRate() == 1.0);

    // Right stick max (+1.0f) with default +/- 8% range -> 1.08
    deck.setPitchBend(1.0f);
    expect(std::abs(deck.effectivePlaybackRate() - 1.08) < 1e-6);

    // Left stick max (-1.0f) -> 0.92
    deck.setPitchBend(-1.0f);
    expect(std::abs(deck.effectivePlaybackRate() - 0.92) < 1e-6);

    // Released to neutral (0.0f) -> 1.00
    deck.setPitchBend(0.0f);
    expect(deck.effectivePlaybackRate() == 1.0);

    // Compound tempo (+5%) and pitch bend (+1.0f with 8% bend range)
    // 1.05 * 1.08 = 1.134
    deck.setTempoPercent(5.0);
    deck.setPitchBend(1.0f);
    expect(std::abs(deck.effectivePlaybackRate() - (1.05 * 1.08)) < 1e-6);
}

void testSeekClamping() {
    gTestName = "Seek Frame Clamping (DEK-007)";
    DeckController deck;
    deck.loadTrack(10'000, 48'000, 0);

    deck.seekFrame(-500.0);
    expect(deck.currentFrame() == 0.0);

    deck.seekFrame(15'000.0);
    expect(deck.currentFrame() == 10'000.0);

    deck.seekFrame(5'000.0);
    expect(deck.currentFrame() == 5'000.0);
}

void testCommandDispatch() {
    gTestName = "DeckCommand dispatch via processCommand";
    DeckController deck;
    deck.processCommand(djplayer::domain::DeckCommand::loadTrack(48'000 * 10, 48'000, 0));
    expect(deck.playState() == PlayState::Ready);

    deck.processCommand(djplayer::domain::DeckCommand::playPause());
    expect(deck.playState() == PlayState::Playing);

    deck.processCommand(djplayer::domain::DeckCommand::tempoStep(5));
    expect(deck.tempoPercent() > 0.0);

    deck.processCommand(djplayer::domain::DeckCommand::cuePress());
    expect(deck.playState() == PlayState::CueStandby);
}

}  // namespace

int main() {
    testInitialStateAndLoad();
    testPlayPause();
    testCueBasicAndRelocate();
    testCuePointSamplerAndLatch();
    testTrackEndBehavior();
    testTempoControls();
    testPitchBend();
    testSeekClamping();
    testCommandDispatch();

    std::printf("deck_controller_tests passed\n");
    return 0;
}
