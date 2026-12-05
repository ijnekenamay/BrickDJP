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

bool isAudioFile(const fs::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".wav" || extension == ".mp3" || extension == ".flac" ||
           extension == ".m4a" || extension == ".aac";
}

void reportQueueFull(AppState& app) {
    app.error = "AUDIO COMMAND QUEUE FULL";
    app.status = "AUDIO BUSY - TRY AGAIN";
}

uint64_t currentPosition(const AppState& app) {
    return app.audio.position();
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
    app.bpmClearHoldStartMs = SDL_GetTicks() | 1u;
}

void cancelBpmClearHold(AppState& app) { app.bpmClearHoldStartMs = 0; }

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
    if (slot < 0 || slot >= static_cast<int>(app.hotCues.size())) return;
    int64_t& cue = app.hotCues[static_cast<std::size_t>(slot)];
    if (remove) {
        cue = -1;
        updateWarmTargets(app);
        app.status = "HOT CUE CLEARED";
    } else if (cue < 0) {
        cue = static_cast<int64_t>(quantizedPosition(app, currentPosition(app)));
        updateWarmTargets(app);
        app.status = "HOT CUE STORED";
    } else {
        setPosition(app, static_cast<uint64_t>(cue), true);
        app.status = "HOT CUE " + std::string(1, static_cast<char>('A' + slot)) + " GO";
    }
}

void togglePlay(AppState& app) {
    if (!app.audio.frames()) {
        app.browsing = true;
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

void browseStep(AppState& app, int direction) {
    if (app.entries.empty()) return;
    app.selected = std::clamp(app.selected + direction, 0, static_cast<int>(app.entries.size()) - 1);
    if (app.selected < app.browseOffset) app.browseOffset = app.selected;
    if (app.selected >= app.browseOffset + 6) app.browseOffset = app.selected - 5;
}

void browseLoadOrEnter(AppState& app, bool load) {
    if (app.entries.empty()) return;
    const auto& selected = app.entries[static_cast<std::size_t>(app.selected)];
    std::error_code ec;
    if (selected.is_directory(ec)) {
        app.directory = selected.path();
        app.selected = 0;
        app.browseOffset = 0;
        refreshDirectory(app);
    } else if (load) {
        loadTrack(app, selected.path());
        app.browsing = false;  // return to the deck at once; errors show there
    }
}

void beatJump(AppState& app, int direction) {
    const uint64_t frames = app.audio.frames();
    if (!frames) return;
    if (!requireBpm(app)) return;
    const uint64_t jump = static_cast<uint64_t>(kAudioRate * 60.0 / app.bpm * 4.0);
    const uint64_t position = currentPosition(app);
    if (direction < 0) setPosition(app, position > jump ? position - jump : 0, app.audio.playing());
    else setPosition(app, std::min(position + jump, frames - 1), app.audio.playing());
    app.status = direction < 0 ? "BEAT JUMP  -4" : "BEAT JUMP  +4";
}

void setLoop(AppState& app, uint64_t loopIn, uint64_t loopOut, bool active) {
    if (!app.audio.setLoop(loopIn, loopOut, active)) {
        reportQueueFull(app);
        return;
    }
    updateWarmTargets(app);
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
// Tap-tempo is printed X (the most used deck action); the Hot Cue page moved to R3.
constexpr SDL_GameControllerButton kTapButton = kPrintedX;
constexpr SDL_GameControllerButton kHotCuePageButton = SDL_CONTROLLER_BUTTON_RIGHTSTICK;

int tempoDirection(bool up) { return (up == kDpadUpRaisesTempo) ? 1 : -1; }

int browseRowsForStage(HoldRepeater::Stage stage) {
    return stage == HoldRepeater::Slow ? 1 : stage == HoldRepeater::Fast ? 5 : 6;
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

void refreshDirectory(AppState& app) {
    app.entries.clear();
    std::error_code ec;
    fs::directory_iterator it(app.directory, ec);
    if (ec) {
        app.error = "CANNOT READ FOLDER";
        return;
    }
    for (const auto& entry : it) {
        std::error_code typeError;
        if (entry.is_directory(typeError) ||
            (entry.is_regular_file(typeError) && isAudioFile(entry.path()))) {
            app.entries.push_back(entry);
        }
    }
    std::sort(app.entries.begin(), app.entries.end(), [](const auto& a, const auto& b) {
        std::error_code ea, eb;
        const bool ad = a.is_directory(ea);
        const bool bd = b.is_directory(eb);
        if (ad != bd) return ad;
        std::string an = a.path().filename().u8string();
        std::string bn = b.path().filename().u8string();
        std::transform(an.begin(), an.end(), an.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(bn.begin(), bn.end(), bn.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return an < bn;
    });
    app.selected = std::clamp(app.selected, 0, std::max(0, static_cast<int>(app.entries.size()) - 1));
    app.browseOffset = std::max(0, std::min(app.browseOffset,
        std::max(0, static_cast<int>(app.entries.size()) - 6)));
}

void handleKeyDown(AppState& app, const SDL_KeyboardEvent& event) {
    if (event.repeat) return;
    const SDL_Keycode key = event.keysym.sym;
    app.shiftDown = (event.keysym.mod & KMOD_SHIFT) != 0;

    if (key == SDLK_ESCAPE) {
        if (app.browsing) app.browsing = false;
        else app.running = false;
        return;
    }
    if (key == SDLK_TAB) {
        app.browsing = !app.browsing;
        app.error.clear();
        return;
    }
    if (app.browsing) {
        if (key == SDLK_UP) startDpadHold(app, true);
        else if (key == SDLK_DOWN) startDpadHold(app, false);
        else if (key == SDLK_RETURN) browseLoadOrEnter(app, false);
        else if (key == SDLK_l) browseLoadOrEnter(app, true);
        else if (key == SDLK_BACKSPACE) {
            if (app.directory != app.musicRoot && app.directory.has_parent_path()) {
                app.directory = app.directory.parent_path();
                app.selected = 0;
                refreshDirectory(app);
            }
        }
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
        setLoop(app, app.loopIn, app.loopOut, false);
        app.status = "LOOP IN SET";
    } else if (key == SDLK_RIGHTBRACKET && app.audio.frames()) {
        app.loopOut = quantizedPosition(app, currentPosition(app));
        const bool active = app.loopOut > app.loopIn;
        setLoop(app, app.loopIn, app.loopOut, active);
        app.status = active ? "LOOP ENGAGED" : "SET LOOP OUT AFTER IN";
    } else if (key == SDLK_BACKSPACE) {
        setLoop(app, app.loopIn, app.loopOut, false);
        app.status = "LOOP EXIT";
    } else if (key >= SDLK_1 && key <= SDLK_4) {
        activateHotCue(app, app.hotCuePage * 4 + static_cast<int>(key - SDLK_1), app.shiftDown);
    }
}

void handleKeyUp(AppState& app, const SDL_KeyboardEvent& event) {
    const SDL_Keycode key = event.keysym.sym;
    if (key == SDLK_c) endCuePreview(app);
    else if (key == SDLK_q || key == SDLK_e) pitchBend(app, 0.0f);
    else if (key == SDLK_DELETE) cancelBpmClearHold(app);
    else if (key == SDLK_UP) stopDpadHold(app, true);
    else if (key == SDLK_DOWN) stopDpadHold(app, false);
    app.shiftDown = (event.keysym.mod & KMOD_SHIFT) != 0;
}

void updateInputRepeat(AppState& app, uint32_t nowMs) {
    if (app.bpmClearHoldStartMs != 0 && nowMs - app.bpmClearHoldStartMs >= kClearBpmHoldMs) {
        app.bpmClearHoldStartMs = 0;
        app.bpmModel.clear();
        syncBpm(app);
        app.status = "BPM CLEARED";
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
    // Select cycles the tempo range on release, unless Start joined it (exit combo).
    if (button == SDL_CONTROLLER_BUTTON_BACK) {
        if (down) {
            app.selectDown = true;
            app.selectCycles = !app.startDown;
            if (app.functionDown) {
                app.selectCycles = false;
                changeTheme(app, -1);
            }
        } else {
            if (app.selectDown && app.selectCycles) cycleTempoRange(app);
            app.selectDown = false;
            app.selectCycles = false;
        }
        return;
    }
    if (button == SDL_CONTROLLER_BUTTON_START) {
        app.startDown = down;
        if (down && app.selectDown) app.selectCycles = false;
    }
    if (!down) {
        if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER ||
            button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) pitchBend(app, 0.0f);
        if (button == kPrintedB) {
            endCuePreview(app);
            cancelBpmClearHold(app);
        }
        if (button == SDL_CONTROLLER_BUTTON_LEFTSTICK) app.browsing = false;
        if (button == kFunctionButton) {
            app.functionDown = false;
            cancelBpmClearHold(app);
        }
        if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) stopDpadHold(app, true);
        if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) stopDpadHold(app, false);
        return;
    }
    if (button == kFunctionButton) {
        app.functionDown = true;
        return;
    }
    if (button == SDL_CONTROLLER_BUTTON_START && app.functionDown) {
        changeTheme(app, 1);
        return;
    }
    if (!app.browsing && (app.functionDown || app.selectDown)) {
        // Function + button: x2 / /2 / clear (hold B) / BPM +-0.01 / grid +-1 ms.
        // Select + button: BPM +-0.1 / grid +-10 ms.
        const bool coarse = !app.functionDown;
        bool handled = true;
        if (!coarse && button == kPrintedX) {
            if (requireBpm(app)) editBpm(app, app.bpmModel.scale(2.0), "BPM x2");
        } else if (!coarse && button == kPrintedY) {
            if (requireBpm(app)) editBpm(app, app.bpmModel.scale(0.5), "BPM /2");
        } else if (!coarse && button == kPrintedB) {
            if (requireBpm(app)) startBpmClearHold(app);
        } else if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER ||
                   button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
            const double step = coarse ? kBpmCoarseStep : kBpmFineStep;
            const double sign = button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER ? 1.0 : -1.0;
            if (requireBpm(app)) editBpm(app, app.bpmModel.nudge(sign * step), "BPM ADJUSTED");
        } else if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ||
                   button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
            const double ms = coarse ? kPhaseCoarseMs : kPhaseFineMs;
            const double sign = button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? 1.0 : -1.0;
            if (requireBpm(app)) editBpm(app, app.bpmModel.shiftPhaseMs(sign * ms), "GRID SHIFTED");
        } else {
            handled = false;
        }
        if (handled) {
            if (app.selectDown) app.selectCycles = false;
            return;
        }
    }
    if (!app.browsing && button == kTapButton) {
        tapTempo(app, timestampMs);
        return;
    }
    if (app.browsing) {
        if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) startDpadHold(app, true);
        else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) startDpadHold(app, false);
        else if (button == kPrintedA) browseLoadOrEnter(app, true);
        else if (button == kPrintedB) {
            if (app.directory != app.musicRoot && app.directory.has_parent_path()) {
                app.directory = app.directory.parent_path();
                app.selected = 0;
                refreshDirectory(app);
            } else {
                app.browsing = false;
            }
        } else if (button == SDL_CONTROLLER_BUTTON_START) app.browsing = false;
        else if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) browseStep(app, -10);
        else if (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) browseStep(app, 10);
        return;
    }
    if (button == kPrintedA) togglePlay(app);
    else if (button == kPrintedB) startCuePreview(app);
    else if (button == kHotCuePageButton) app.hotCuePage = 1 - app.hotCuePage;
    else if (button == kPrintedY) toggleQuantize(app);
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) startDpadHold(app, true);
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) startDpadHold(app, false);
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) beatJump(app, -1);
    else if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) beatJump(app, 1);
    else if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) pitchBend(app, -0.04f);
    else if (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) pitchBend(app, 0.04f);
    else if (button == SDL_CONTROLLER_BUTTON_START) app.browsing = true;
}

void handleControllerAxis(AppState& app, const SDL_ControllerAxisEvent& event) {
    if (event.axis == SDL_CONTROLLER_AXIS_LEFTX &&
        std::abs(static_cast<int>(event.value)) > 14000 && app.audio.frames()) {
        const int64_t delta = static_cast<int64_t>(event.value) * 5;
        const int64_t next = std::clamp(static_cast<int64_t>(currentPosition(app)) + delta,
                                        int64_t{0}, static_cast<int64_t>(app.audio.frames() - 1));
        setPosition(app, static_cast<uint64_t>(next), app.audio.playing());
    }
}

} // namespace brickdjp
