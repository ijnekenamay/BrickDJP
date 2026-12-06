#include "input/Input.h"

#include "core/TrackLoader.h"
#include "core/themes.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <system_error>

namespace brickdjp {
namespace fs = std::filesystem;
namespace {

constexpr int kAudioRate = 48000;
constexpr int kTriggerPressThreshold = 12000;  // SDL analogue triggers: 0..32767.
constexpr std::array<double, 4> kTempoRanges{{6.0, 10.0, 16.0, 100.0}};

double tempoRange(const AppState& app) {
    const std::size_t index = static_cast<std::size_t>(
        std::clamp(app.tempoRangeIndex, 0, static_cast<int>(kTempoRanges.size()) - 1));
    return kTempoRanges[index];
}

double effectiveRate(const AppState& app) {
    return std::clamp((1.0 + app.tempoPercent / 100.0) *
                      (1.0 + static_cast<double>(app.bend)), 0.01, 2.0);
}

void reportQueueFull(AppState& app) {
    app.error = "AUDIO COMMAND QUEUE FULL";
    app.status = "AUDIO BUSY - TRY AGAIN";
}

uint64_t currentPosition(const AppState& app) {
    return app.audio.position();
}

void markCuesDirty(AppState& app) {
    app.cuesDirty = true;
    app.cuesDirtyAtMs = SDL_GetTicks();
}

uint64_t quantizedPosition(const AppState& app, uint64_t position) {
    if (!app.quantize || !app.bpmModel.set || app.bpm <= 0.0) return position;
    const double beatFrames = static_cast<double>(kAudioRate) * 60.0 / app.bpm;
    const double phase = static_cast<double>(app.bpmModel.phase);
    const uint64_t snapped = static_cast<uint64_t>(std::max(
        0.0, phase + std::round((static_cast<double>(position) - phase) / beatFrames) * beatFrames));
    const uint64_t frames = app.audio.frames();
    return frames ? std::min(snapped, frames - 1) : snapped;
}

void setPosition(AppState& app, uint64_t frame, bool startPlaying) {
    if (!app.audio.seek(frame, startPlaying)) reportQueueFull(app);
}

void updateRate(AppState& app) {
    const float bendRate = 1.0f + app.bend;
    const float stretchRate = static_cast<float>(1.0 + app.tempoPercent / 100.0);
    const float playbackRate = app.masterTempo
        ? std::clamp(bendRate, 0.01f, 2.0f)
        : static_cast<float>(effectiveRate(app));
    if (!app.audio.setRate(playbackRate, app.masterTempo, stretchRate)) {
        reportQueueFull(app);
    }
}

void adjustTempoStep(AppState& app, int direction, double step, bool repeat) {
    app.tempoState.percent = app.tempoPercent;
    app.tempoState.detentUntilMs = app.tempoDetentUntilMs;
    const bool changed = stepTempo(app.tempoState, direction, step, tempoRange(app),
                                   repeat, SDL_GetTicks());
    app.tempoDetentUntilMs = app.tempoState.detentUntilMs;
    app.tempoPercent = app.tempoState.percent;
    if (changed) updateRate(app);
}

void cycleTempoRange(AppState& app) {
    app.tempoRangeIndex = (app.tempoRangeIndex + 1) %
                          static_cast<int>(kTempoRanges.size());
    const double range = tempoRange(app);
    app.tempoPercent = std::clamp(app.tempoPercent, -range, range);
    updateRate(app);
    app.status = "TEMPO RANGE CHANGED";
}

void toggleMasterTempo(AppState& app) {
    app.masterTempo = !app.masterTempo;
    updateRate(app);
    app.status = app.masterTempo ? "MASTER TEMPO ON" : "MASTER TEMPO OFF";
}

constexpr uint32_t kThemeOverlayMs = 1500;

void changeTheme(AppState& app, int delta) {
    app.themeIndex = static_cast<int>(wrapThemeIndex(app.themeIndex + delta));
    app.themeOverlayUntilMs = SDL_GetTicks() + kThemeOverlayMs;
}

void pitchBend(AppState& app, float amount) {
    app.bend = amount;
    updateRate(app);
}

void syncBpm(AppState& app) {
    app.bpm = app.bpmModel.set ? app.bpmModel.bpm : 0.0;
    app.originalBpm = app.bpm;
    if (app.bpmModel.dirty) app.bpmDirtyAtMs = SDL_GetTicks();
}

void showSetBpmHint(AppState& app) {
    app.setBpmHintUntilMs = SDL_GetTicks() + kSetBpmHintMs;
}

bool requireBpm(AppState& app) {
    if (app.bpmModel.set) return true;
    showSetBpmHint(app);
    return false;
}

void tapTempo(AppState& app, uint32_t eventMs) {
    std::optional<int64_t> position;
    if (app.audio.playing()) {
        position = tapSongPosition(currentPosition(app), SDL_GetTicks(), eventMs,
                                   effectiveRate(app), kOutputLatencyMs);
    }
    const auto result = app.bpmModel.tapAt(eventMs, position, app.tempoPercent,
                                           static_cast<int64_t>(app.cuePosition));
    if (result.updated) {
        syncBpm(app);
        app.status = result.confirmed ? "TAP BPM SET" : "TAP BPM (PROVISIONAL)";
    }
}

void editBpm(AppState& app, bool changed, const char* status) {
    if (!changed) return;
    syncBpm(app);
    app.status = status;
}

void startBpmClearHold(AppState& app) {
    if (!app.bpmModel.set) return;
    app.bpmClearHoldStartMs = SDL_GetTicks();
    app.bpmClearHolding = true;
}

void cancelBpmClearHold(AppState& app) { app.bpmClearHolding = false; }

void toggleQuantize(AppState& app) {
    if (!requireBpm(app)) return;
    app.quantize = !app.quantize;
    app.status = app.quantize ? "QUANTIZE ON" : "QUANTIZE OFF";
}

void startCuePreview(AppState& app) {
    if (app.audio.frames() == 0) return;
    if (app.audio.playing()) {
        setPosition(app, app.cuePosition, false);
        return;
    }
    if (currentPosition(app) != app.cuePosition) {
        app.cuePosition = quantizedPosition(app, currentPosition(app));
        updateWarmTargets(app);
        setPosition(app, app.cuePosition, false);
        app.status = "CUE POINT SET";
        return;
    }
    setPosition(app, app.cuePosition, true);
    app.cuePreview = true;
}

void endCuePreview(AppState& app) {
    if (!app.cuePreview) return;
    setPosition(app, app.cuePosition, false);
    app.cuePreview = false;
}

void activateHotCue(AppState& app, int slot, bool remove) {
    if (!app.audio.frames() || slot < 0 || slot >= static_cast<int>(app.hotCues.size())) return;
    int64_t& cue = app.hotCues[static_cast<std::size_t>(slot)];
    if (remove) {
        cue = -1;
        updateWarmTargets(app);
        markCuesDirty(app);
        app.status = "HOT CUE CLEARED";
    } else if (cue < 0) {
        cue = static_cast<int64_t>(quantizedPosition(app, currentPosition(app)));
        updateWarmTargets(app);
        markCuesDirty(app);
        app.status = "HOT CUE STORED";
    } else {
        setPosition(app, static_cast<uint64_t>(cue), true);
        app.status = "HOT CUE " + std::string(1, static_cast<char>('A' + slot)) + " GO";
    }
}

void togglePlay(AppState& app) {
    if (!app.audio.frames()) {
        resetInputState(app);
        openBrowser(app);
        return;
    }
    if (app.audio.playing()) {
        if (!app.audio.pause()) reportQueueFull(app);
        app.cuePreview = false;
    } else if (currentPosition(app) >= app.audio.frames()) {
        setPosition(app, app.cuePosition, true);
    } else if (!app.audio.play()) {
        reportQueueFull(app);
    }
}

void rememberBrowser(AppState& app) {
    if (app.browserLoading || app.directory.empty()) return;
    BrowserPosition position;
    if (!app.entries.empty()) {
        const auto& entry = app.entries[static_cast<std::size_t>(app.selected)];
        position.name = entry.name;
        position.directory = entry.directory;
    }
    position.offset = app.browseOffset;
    app.browserHistory.folders[app.directory] = std::move(position);
    app.browserHistory.lastDirectory = app.directory;
    app.browserHistoryDirty = true;
    app.browserHistoryDirtyAtMs = SDL_GetTicks();
}

void browseStep(AppState& app, int direction) {
    if (app.entries.empty()) return;
    app.selected = std::clamp(app.selected + direction, 0, static_cast<int>(app.entries.size()) - 1);
    app.browseOffset = browserScrollOffset(app.selected, app.browseOffset,
                                          static_cast<int>(app.entries.size()),
                                          browserVisibleRows());
    rememberBrowser(app);
}

void browseGroup(AppState& app, int direction) {
    if (app.entries.empty()) return;
    const int group = app.entries[static_cast<std::size_t>(app.selected)].group;
    const int index = browserGroupJump(app.browserGroupFirst, group, direction);
    if (index >= 0) browseStep(app, index - app.selected);
}

void browseParent(AppState& app) {
    if (app.directory != app.musicRoot && app.directory.has_parent_path() &&
        app.directory.parent_path() != app.directory) {
        rememberBrowser(app);
        const fs::path child = app.directory;
        app.directory = child.parent_path();
        refreshDirectory(app);
        app.browserRequestedPosition.name = child.filename().u8string();
        app.browserRequestedPosition.directory = true;
    } else {
        resetInputState(app);
        app.browsing = false;
    }
}

void browseLoadOrEnter(AppState& app, bool load) {
    if (app.entries.empty()) return;
    const auto& selected = app.entries[static_cast<std::size_t>(app.selected)];
    const fs::path path = app.directory / fs::u8path(selected.name);
    if (selected.directory) {
        rememberBrowser(app);
        app.directory = path;
        app.selected = 0;
        app.browseOffset = 0;
        refreshDirectory(app);
    } else if (load) {
        rememberBrowser(app);
        loadTrack(app, path);
        resetInputState(app);
        app.browsing = false;  // return to the deck at once; errors show there
    }
}

void beatJump(AppState& app, int direction) {
    const uint64_t frames = app.audio.frames();
    if (!frames) return;
    if (!requireBpm(app)) return;
    const int beats = 1 << std::clamp(app.beatJumpIndex, 0, 5);
    const uint64_t jump = static_cast<uint64_t>(kAudioRate * 60.0 / app.bpm * beats);
    const uint64_t position = currentPosition(app);
    if (direction < 0) setPosition(app, position > jump ? position - jump : 0, app.audio.playing());
    else setPosition(app, std::min(position + jump, frames - 1), app.audio.playing());
    app.status = std::string("BEAT JUMP  ") + (direction < 0 ? "-" : "+") +
                 std::to_string(beats);
}

void setLoop(AppState& app, uint64_t loopIn, uint64_t loopOut, bool active) {
    if (!app.audio.setLoop(loopIn, loopOut, active)) {
        reportQueueFull(app);
        return;
    }
    updateWarmTargets(app);
}

void cycleLoopController(AppState& app) {
    if (!app.audio.frames()) return;
    LoopStateView current{app.loopIn, app.loopOut, app.loopStage};
    const LoopCycleOutcome outcome = cycleLoop(
        current, quantizedPosition(app, currentPosition(app)), app.audio.frames());
    if (!outcome.apply) return;
    app.loopIn = outcome.loopIn;
    app.loopOut = outcome.loopOut;
    app.loopStage = outcome.stage;
    setLoop(app, app.loopIn, app.loopOut, outcome.active);
    markCuesDirty(app);
    app.status = outcome.status;
}

void adjustLoopLengthController(AppState& app, bool doubleLength) {
    if (!requireBpm(app)) return;
    const double beatFrames = app.bpm > 0.0
        ? static_cast<double>(kAudioRate) * 60.0 / app.bpm : 0.0;
    LoopStateView current{app.loopIn, app.loopOut, app.loopStage};
    const LoopLengthOutcome outcome = adjustLoopLength(
        current, true, quantizedPosition(app, currentPosition(app)),
        app.audio.frames(), beatFrames, doubleLength);
    if (outcome.status == LoopLengthOutcome::Status::NoTrack) return;
    if (outcome.status != LoopLengthOutcome::Status::Applied) {
        showSetBpmHint(app);
        return;
    }
    app.loopIn = outcome.loopIn;
    app.loopOut = outcome.loopOut;
    app.loopStage = outcome.stage;
    setLoop(app, app.loopIn, app.loopOut, outcome.active);
    markCuesDirty(app);
    app.status = outcome.beatLoopStarted ? "BEAT LOOP 4"
        : (doubleLength ? "LOOP x2" : "LOOP /2");
}

// Printed "A" confirms, printed "B" goes back; kSwapAB maps them onto SDL names.
constexpr SDL_GameControllerButton kPrintedA =
    kSwapAB ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
constexpr SDL_GameControllerButton kPrintedB =
    kSwapAB ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_B;
// Assumed Function modifier on the Brick (fine tempo); adjust here if needed.
constexpr SDL_GameControllerButton kFunctionButton = SDL_CONTROLLER_BUTTON_GUIDE;
// Printed X / Y follow the same diagonal swap as A / B on Nintendo-style layouts.
constexpr bool kSwapXY = kSwapAB;
constexpr SDL_GameControllerButton kPrintedX =
    kSwapXY ? SDL_CONTROLLER_BUTTON_Y : SDL_CONTROLLER_BUTTON_X;
constexpr SDL_GameControllerButton kPrintedY =
    kSwapXY ? SDL_CONTROLLER_BUTTON_X : SDL_CONTROLLER_BUTTON_Y;
bool mapControllerButton(SDL_GameControllerButton button, InputButton& mapped) {
    if (button == kPrintedA) mapped = InputButton::A;
    else if (button == kPrintedB) mapped = InputButton::B;
    else if (button == kPrintedX) mapped = InputButton::X;
    else if (button == kPrintedY) mapped = InputButton::Y;
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) mapped = InputButton::Up;
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) mapped = InputButton::Down;
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) mapped = InputButton::Left;
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) mapped = InputButton::Right;
    else if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) mapped = InputButton::L1;
    else if (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) mapped = InputButton::R1;
    else if (button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) mapped = InputButton::R3;
    else if (button == SDL_CONTROLLER_BUTTON_BACK) mapped = InputButton::Select;
    else if (button == SDL_CONTROLLER_BUTTON_START) mapped = InputButton::Start;
    else return false;
    return true;
}

int tempoDirection(bool up) { return (up == kDpadUpRaisesTempo) ? 1 : -1; }

int browseRowsForStage(HoldRepeater::Stage stage) {
    return stage == HoldRepeater::Slow ? 1 : stage == HoldRepeater::Fast ? 5
                                                                        : browserVisibleRows();
}

void startDpadHold(AppState& app, bool up) {
    const uint32_t now = SDL_GetTicks();
    const int sign = up ? -1 : 1;  // browser: up moves toward row 0
    if (app.browsing) {
        browseStep(app, sign);
        app.dpadHoldIsTempo = false;
        app.dpadHold.press(sign, now);
    } else {
        const int direction = tempoDirection(up);
        adjustTempoStep(app, direction,
                        (app.functionDown || app.shiftDown) ? kTempoFineStep : kTempoStep, false);
        app.dpadHoldIsTempo = true;
        app.dpadHold.press(direction, now);
    }
}

void stopDpadHold(AppState& app, bool up) {
    const int expected = app.dpadHoldIsTempo ? tempoDirection(up) : (up ? -1 : 1);
    if (app.dpadHold.direction() == expected) app.dpadHold.release();
}

} // namespace

void resetInputState(AppState& app) {
    endCuePreview(app);
    if (app.bend != 0.0f) pitchBend(app, 0.0f);
    app.dpadHold.release();
    app.editHold.release();
    app.browserPageHold.release();
    app.browserTabHold.release();
    app.browserLeftTrigger = false;
    app.browserRightTrigger = false;
    cancelBpmClearHold(app);
    app.leftTriggerDown = false;
    app.rightTriggerDown = false;
    app.rightTriggerUsed = false;
    app.functionDown = false;
    app.shiftDown = false;
    app.selectDown = false;
    app.selectCycles = false;
    app.startDown = false;
    app.rightStickLoopDirection = 0;
    app.rightStickJumpDirection = 0;
}

void refreshDirectory(AppState& app) {
    const auto previous = app.browserHistory.folders.find(app.directory);
    app.browserRequestedPosition = previous == app.browserHistory.folders.end()
        ? BrowserPosition{} : previous->second;
    app.entries.clear();
    app.browserGroupFirst.fill(-1);
    app.browserLoading = true;
    app.browserHistory.lastDirectory = app.directory;
    app.browserHistoryDirty = true;
    app.browserHistoryDirtyAtMs = SDL_GetTicks();
    std::string error;
    if (!app.browserScanner.request(app.directory, error)) {
        app.browserLoading = false;
        app.error = error;
        SDL_Log("%s", error.c_str());
    }
}

void pollBrowser(AppState& app) {
    BrowserListing listing;
    if (!app.browserScanner.take(listing)) return;
    app.browserLoading = false;
    if (!listing.error.empty()) {
        app.error = listing.error;
        SDL_Log("%s", app.error.c_str());
        return;
    }
    if (listing.directory != app.directory) {
        const fs::path relative = app.directory.lexically_relative(listing.directory);
        if (!relative.empty()) {
            app.browserRequestedPosition.name = relative.begin()->u8string();
            app.browserRequestedPosition.directory = true;
        }
    }
    app.directory = std::move(listing.directory);
    app.browserScanMicroseconds = listing.scanMicroseconds;
    app.browserSortMicroseconds = listing.sortMicroseconds;
    app.entries = std::move(listing.entries);
    app.browserGroupFirst = listing.first;
    app.selected = browserFindSelection(app.entries, app.browserRequestedPosition);
    app.browseOffset = browserScrollOffset(app.selected, app.browserRequestedPosition.offset,
        static_cast<int>(app.entries.size()), browserVisibleRows());
    app.error.clear();
    rememberBrowser(app);
}

void openBrowser(AppState& app) {
    app.browsing = true;
    if (!app.trackPath.empty()) app.directory = app.trackPath.parent_path();
    else if (!app.browserHistory.lastDirectory.empty())
        app.directory = app.browserHistory.lastDirectory;
    refreshDirectory(app);
    if (!app.trackPath.empty()) {
        app.browserRequestedPosition.name = app.trackPath.filename().u8string();
        app.browserRequestedPosition.directory = false;
    }
}

void saveBrowserState(AppState& app) {
    if (!app.browserHistoryDirty || app.browserHistoryFile.empty()) return;
    std::string error;
    if (saveBrowserHistory(app.browserHistoryFile, app.browserHistory, error)) {
        app.browserHistoryDirty = false;
    } else {
        app.error = error;
        app.browserHistoryDirtyAtMs = SDL_GetTicks();
        SDL_Log("%s", error.c_str());
    }
}

void handleKeyDown(AppState& app, const SDL_KeyboardEvent& event) {
    if (event.repeat) return;
    const SDL_Keycode key = event.keysym.sym;
    app.shiftDown = (event.keysym.mod & KMOD_SHIFT) != 0;

    if (key == SDLK_ESCAPE) {
        if (app.browsing) {
            resetInputState(app);
            app.browsing = false;
        }
        else app.running = false;
        return;
    }
    if (key == SDLK_TAB) {
        resetInputState(app);
        if (app.browsing) { rememberBrowser(app); app.browsing = false; }
        else openBrowser(app);
        app.error.clear();
        return;
    }
    if (app.browsing) {
        if (key == SDLK_UP) startDpadHold(app, true);
        else if (key == SDLK_DOWN) startDpadHold(app, false);
        else if (key == SDLK_RETURN) browseLoadOrEnter(app, false);
        else if (key == SDLK_l) browseLoadOrEnter(app, true);
        else if (key == SDLK_BACKSPACE) browseParent(app);
        else if (key == SDLK_PAGEUP) browseStep(app, -browserVisibleRows());
        else if (key == SDLK_PAGEDOWN) browseStep(app, browserVisibleRows());
        else if (key == SDLK_LEFT) browseGroup(app, -1);
        else if (key == SDLK_RIGHT) browseGroup(app, 1);
        return;
    }

    if (key == SDLK_SPACE) togglePlay(app);
    else if (key == SDLK_c) startCuePreview(app);
    else if (key == SDLK_UP) startDpadHold(app, true);
    else if (key == SDLK_DOWN) startDpadHold(app, false);
    else if (key == SDLK_q) pitchBend(app, -0.04f);
    else if (key == SDLK_e) pitchBend(app, 0.04f);
    else if (key == SDLK_LEFT) beatJump(app, -1);
    else if (key == SDLK_RIGHT) beatJump(app, 1);
    else if (key == SDLK_x) app.hotCuePage = 1 - app.hotCuePage;
    else if (key == SDLK_y) toggleQuantize(app);
    else if (key == SDLK_t) tapTempo(app, event.timestamp);
    else if (key == SDLK_r) cycleTempoRange(app);
    else if (key == SDLK_m) toggleMasterTempo(app);
    else if (key == SDLK_o) {
        if (requireBpm(app)) editBpm(app, app.bpmModel.scale(2.0), "BPM x2");
    } else if (key == SDLK_h) {
        if (requireBpm(app)) editBpm(app, app.bpmModel.scale(0.5), "BPM /2");
    } else if (key == SDLK_EQUALS || key == SDLK_MINUS) {
        if (requireBpm(app)) {
            const double step = app.shiftDown ? kBpmCoarseStep : kBpmFineStep;
            editBpm(app, app.bpmModel.nudge(key == SDLK_EQUALS ? step : -step), "BPM ADJUSTED");
        }
    } else if (key == SDLK_COMMA || key == SDLK_PERIOD) {
        if (requireBpm(app)) {
            const double ms = app.shiftDown ? kPhaseCoarseMs : kPhaseFineMs;
            editBpm(app, app.bpmModel.shiftPhaseMs(key == SDLK_PERIOD ? ms : -ms), "GRID SHIFTED");
        }
    } else if (key == SDLK_DELETE) {
        startBpmClearHold(app);
    } else if (key == SDLK_LEFTBRACKET) {
        app.loopIn = quantizedPosition(app, currentPosition(app));
        app.loopOut = 0;
        app.loopStage = LoopStage::InSet;
        setLoop(app, app.loopIn, app.loopOut, false);
        markCuesDirty(app);
        app.status = "LOOP IN SET";
    } else if (key == SDLK_RIGHTBRACKET && app.audio.frames()) {
        app.loopOut = quantizedPosition(app, currentPosition(app));
        const bool active = app.loopOut > app.loopIn;
        app.loopStage = active ? LoopStage::Active : LoopStage::InSet;
        setLoop(app, app.loopIn, app.loopOut, active);
        markCuesDirty(app);
        app.status = active ? "LOOP ENGAGED" : "SET LOOP OUT AFTER IN";
    } else if (key == SDLK_BACKSPACE) {
        app.loopStage = app.loopOut > app.loopIn
            ? LoopStage::Exited : LoopStage::None;
        if (app.loopStage == LoopStage::None) {
            app.loopIn = 0;
            app.loopOut = 0;
        }
        setLoop(app, app.loopIn, app.loopOut, false);
        markCuesDirty(app);
        app.status = "LOOP EXIT";
    } else if (key >= SDLK_1 && key <= SDLK_4) {
        activateHotCue(app, app.hotCuePage * 4 + static_cast<int>(key - SDLK_1), app.shiftDown);
    }
}

void handleKeyUp(AppState& app, const SDL_KeyboardEvent& event) {
    const SDL_Keycode key = event.keysym.sym;
    if (key == SDLK_c) endCuePreview(app);
    else if (!app.browsing && (key == SDLK_q || key == SDLK_e)) pitchBend(app, 0.0f);
    else if (key == SDLK_DELETE) cancelBpmClearHold(app);
    else if (key == SDLK_UP) stopDpadHold(app, true);
    else if (key == SDLK_DOWN) stopDpadHold(app, false);
    app.shiftDown = (event.keysym.mod & KMOD_SHIFT) != 0;
}

void updateInputRepeat(AppState& app, uint32_t nowMs) {
    if (app.browsing) {
        app.browserPageHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage) {
            browseStep(app, direction * browserVisibleRows());
        });
        app.browserTabHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage) {
            browseGroup(app, direction);
        });
    }
    if (app.bpmClearHolding && nowMs - app.bpmClearHoldStartMs >= kClearBpmHoldMs) {
        app.bpmClearHolding = false;
        app.bpmModel.clear();
        syncBpm(app);
        app.status = "BPM CLEARED";
    }
    if (app.editHold.active()) {
        app.editHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage stage) {
            if (!app.functionDown || app.browsing || !requireBpm(app)) return;
            const bool fast = stage != HoldRepeater::Slow;
            if (app.editHoldIsBpm) {
                editBpm(app, app.bpmModel.nudge(direction *
                    (fast ? kBpmCoarseStep : kBpmFineStep)), "BPM ADJUSTED");
            } else {
                editBpm(app, app.bpmModel.shiftPhaseMs(direction *
                    (fast ? kPhaseCoarseMs : kPhaseFineMs)), "GRID SHIFTED");
            }
        });
    }
    if (!app.dpadHold.active()) return;
    if (app.dpadHoldIsTempo == app.browsing) {  // screen changed mid-hold
        app.dpadHold.release();
        return;
    }
    const bool fine = app.functionDown || app.shiftDown;
    if (app.dpadHoldIsTempo) {
        app.dpadHold.poll(nowMs, !fine, [&](int direction, HoldRepeater::Stage stage) {
            const double step = fine ? kTempoFineStep
                : (stage == HoldRepeater::Slow ? kTempoStep
                                               : kTempoStep * kFastStepMultiplier);
            adjustTempoStep(app, direction, step, true);
        });
    } else {
        app.dpadHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage stage) {
            browseStep(app, direction * browseRowsForStage(stage));
        });
    }
}

void handleControllerButton(AppState& app, SDL_GameControllerButton button, bool down,
                            uint32_t timestampMs) {
    if (down && app.rightTriggerDown) app.rightTriggerUsed = true;
    if (button == kFunctionButton) {
        app.functionDown = down;
        if (!down) {
            cancelBpmClearHold(app);
            app.editHold.release();
            app.dpadHold.release();
        }
        return;
    }
    InputButton mapped = InputButton::A;
    const bool known = mapControllerButton(button, mapped);
    if (app.browsing) {
        if (!down) {
            if (button == kPrintedB) endCuePreview(app);
            if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) stopDpadHold(app, true);
            if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) stopDpadHold(app, false);
            if ((button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER &&
                 app.browserPageHold.direction() < 0) ||
                (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER &&
                 app.browserPageHold.direction() > 0)) app.browserPageHold.release();
            if (button == SDL_CONTROLLER_BUTTON_LEFTSTICK) {
                resetInputState(app);
                app.browsing = false;
            }
            return;
        }
        if (!known) return;
        if (app.functionDown && (mapped == InputButton::Start ||
                                 mapped == InputButton::Select)) {
            changeTheme(app, mapped == InputButton::Start ? 1 : -1);
        } else if (mapped == InputButton::Up || mapped == InputButton::Down) {
            startDpadHold(app, mapped == InputButton::Up);
        } else if (mapped == InputButton::A) {
            browseLoadOrEnter(app, true);
        } else if (mapped == InputButton::B) {
            browseParent(app);
        } else if (mapped == InputButton::Start) {
            resetInputState(app);
            app.browsing = false;
        } else if (mapped == InputButton::L1 || mapped == InputButton::R1) {
            const int direction = mapped == InputButton::L1 ? -1 : 1;
            browseStep(app, direction * browserVisibleRows());
            app.browserPageHold.press(direction, timestampMs);
        }
        return;
    }
    if (!down) {
        if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER ||
            button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) pitchBend(app, 0.0f);
        if (button == kPrintedB) {
            endCuePreview(app);
            cancelBpmClearHold(app);
        }
        if (button == SDL_CONTROLLER_BUTTON_LEFTSTICK && app.browsing) {
            resetInputState(app);
            app.browsing = false;
        }
        if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) stopDpadHold(app, true);
        if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) stopDpadHold(app, false);
        if (known && app.editHoldButton == mapped) app.editHold.release();
        if (button == SDL_CONTROLLER_BUTTON_START) app.startDown = false;
        if (button == SDL_CONTROLLER_BUTTON_BACK) app.selectDown = false;
        return;
    }
    if (button == SDL_CONTROLLER_BUTTON_START) app.startDown = true;
    if (button == SDL_CONTROLLER_BUTTON_BACK) app.selectDown = true;
    if (!known) return;

    uint8_t modifiers = app.functionDown ? FunctionModifier : NoModifier;
    if (app.leftTriggerDown &&
        (mapped == InputButton::A || mapped == InputButton::B ||
         mapped == InputButton::X || mapped == InputButton::Y)) {
        modifiers |= L2Modifier;
    }
    const InputBinding* binding = findInputBinding(modifiers, mapped);
    if (!binding) return;
    const InputAction action = binding->action;
    if (action == InputAction::ThemeNext || action == InputAction::ThemePrevious) {
        changeTheme(app, action == InputAction::ThemeNext ? 1 : -1);
        return;
    }
    switch (action) {
        case InputAction::Play: togglePlay(app); break;
        case InputAction::Cue: startCuePreview(app); break;
        case InputAction::Tap: tapTempo(app, timestampMs); break;
        case InputAction::Quantize: toggleQuantize(app); break;
        case InputAction::TempoUp: case InputAction::FineUp: startDpadHold(app, true); break;
        case InputAction::TempoDown: case InputAction::FineDown: startDpadHold(app, false); break;
        case InputAction::JumpLeft: beatJump(app, -1); break;
        case InputAction::JumpRight: beatJump(app, 1); break;
        case InputAction::BendDown: pitchBend(app, -0.04f); break;
        case InputAction::BendUp: pitchBend(app, 0.04f); break;
        case InputAction::Page: app.hotCuePage = 1 - app.hotCuePage; break;
        case InputAction::Range: cycleTempoRange(app); break;
        case InputAction::Browse: resetInputState(app); openBrowser(app); break;
        case InputAction::BpmDouble:
            if (requireBpm(app)) editBpm(app, app.bpmModel.scale(2.0), "BPM x2");
            break;
        case InputAction::BpmHalf:
            if (requireBpm(app)) editBpm(app, app.bpmModel.scale(0.5), "BPM /2");
            break;
        case InputAction::ClearBpm: startBpmClearHold(app); break;
        case InputAction::HotA: case InputAction::HotB:
        case InputAction::HotC: case InputAction::HotD:
            activateHotCue(app, app.hotCuePage * 4 +
                static_cast<int>(action) - static_cast<int>(InputAction::HotA), false);
            break;
        case InputAction::DeleteA: case InputAction::DeleteB:
        case InputAction::DeleteC: case InputAction::DeleteD:
            activateHotCue(app, app.hotCuePage * 4 +
                static_cast<int>(action) - static_cast<int>(InputAction::DeleteA), true);
            break;
        case InputAction::GridLeft: case InputAction::GridRight:
        case InputAction::BpmDown: case InputAction::BpmUp: {
            const bool bpm = action == InputAction::BpmDown || action == InputAction::BpmUp;
            const int direction = (action == InputAction::GridLeft ||
                                   action == InputAction::BpmDown) ? -1 : 1;
            if (requireBpm(app)) {
                if (bpm) editBpm(app, app.bpmModel.nudge(direction * kBpmFineStep), "BPM ADJUSTED");
                else editBpm(app, app.bpmModel.shiftPhaseMs(direction * kPhaseFineMs), "GRID SHIFTED");
                app.editHoldButton = mapped;
                app.editHoldIsBpm = bpm;
                app.editHold.press(direction, timestampMs);
            }
            break;
        }
        default: break;
    }
}

void handleControllerAxis(AppState& app, const SDL_ControllerAxisEvent& event) {
    if (app.browsing) {
        if (event.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ||
            event.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            const bool left = event.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT;
            bool& held = left ? app.browserLeftTrigger : app.browserRightTrigger;
            const bool pressed = static_cast<int>(event.value) >= kTriggerPressThreshold;
            const int direction = left ? -1 : 1;
            if (pressed && !held) {
                browseGroup(app, direction);
                app.browserTabHold.press(direction, event.timestamp);
            } else if (!pressed && held && app.browserTabHold.direction() == direction) {
                app.browserTabHold.release();
            }
            held = pressed;
        }
        return;
    }
    if (event.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ||
        event.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
        const bool pressed = static_cast<int>(event.value) >= kTriggerPressThreshold;
        if (event.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) {
            if (pressed && !app.leftTriggerDown) {
                if (app.rightTriggerDown) app.rightTriggerUsed = true;
                if (app.functionDown) cancelBpmClearHold(app);
            }
            app.leftTriggerDown = pressed;
        } else if (pressed && !app.rightTriggerDown) {
            app.rightTriggerDown = true;
            app.rightTriggerUsed = app.leftTriggerDown || app.functionDown;
            app.rightTriggerDownAtMs = event.timestamp;
        } else if (!pressed && app.rightTriggerDown) {
            const bool tap = !app.rightTriggerUsed &&
                event.timestamp - app.rightTriggerDownAtMs <= kLoopTapMaxMs;
            app.rightTriggerDown = false;
            if (tap && !app.browsing && findInputBinding(0, InputButton::R2))
                cycleLoopController(app);
        }
        return;
    }
    if (event.axis == SDL_CONTROLLER_AXIS_RIGHTY || event.axis == SDL_CONTROLLER_AXIS_RIGHTX) {
        const int value = static_cast<int>(event.value);
        const int direction = value < -14000 ? -1 : (value > 14000 ? 1 : 0);
        int& previous = event.axis == SDL_CONTROLLER_AXIS_RIGHTY
            ? app.rightStickLoopDirection : app.rightStickJumpDirection;
        if (direction != previous) {
            previous = direction;
            if (direction == 0) return;
            if (app.rightTriggerDown) app.rightTriggerUsed = true;
            if (app.browsing || app.functionDown) return;
            const InputButton mapped = event.axis == SDL_CONTROLLER_AXIS_RIGHTY
                ? (direction < 0 ? InputButton::StickUp : InputButton::StickDown)
                : (direction < 0 ? InputButton::StickLeft : InputButton::StickRight);
            const InputBinding* binding = findInputBinding(0, mapped);
            if (!binding) return;
            if (binding->action == InputAction::LoopDouble ||
                binding->action == InputAction::LoopHalf) {
                adjustLoopLengthController(app, binding->action == InputAction::LoopDouble);
            } else {
                app.beatJumpIndex = std::clamp(app.beatJumpIndex +
                    (binding->action == InputAction::JumpMore ? 1 : -1), 0, 5);
                app.status = "BEAT JUMP " + std::to_string(1 << app.beatJumpIndex) + " BEATS";
            }
        }
        return;
    }
    if (app.rightTriggerDown && std::abs(static_cast<int>(event.value)) > 14000)
        app.rightTriggerUsed = true;
    if (event.axis == SDL_CONTROLLER_AXIS_LEFTX &&
        std::abs(static_cast<int>(event.value)) > 14000 && app.audio.frames()) {
        const int64_t delta = static_cast<int64_t>(event.value) * 5;
        const int64_t next = std::clamp(static_cast<int64_t>(currentPosition(app)) + delta,
                                        int64_t{0}, static_cast<int64_t>(app.audio.frames() - 1));
        setPosition(app, static_cast<uint64_t>(next), app.audio.playing());
    }
}

} // namespace brickdjp
