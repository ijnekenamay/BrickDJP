#include "core/AppState.h"
#include "core/MemoryBudget.h"
#include "core/SessionPersistence.h"
#include "core/TrackLoader.h"
#include "input/Input.h"
#include "ui/Renderer.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

namespace {

brickdjp::SessionState captureSession(const brickdjp::AppState& app) {
    brickdjp::SessionState state;
    state.trackPath = app.trackPath;
    state.position = app.audio.position();
    state.bpm = app.bpm;
    state.originalBpm = app.originalBpm;
    state.tempoPercent = app.tempoPercent;
    state.tempoRangeIndex = app.tempoRangeIndex;
    state.masterTempo = app.masterTempo;
    state.wasPlaying = app.audio.playing();
    state.cuePosition = app.cuePosition;
    state.loopIn = app.loopIn;
    state.loopOut = app.loopOut;
    state.loopEnabled = app.audio.loopActive();
    state.hotCues = app.hotCues;
    return state;
}

bool applySession(brickdjp::AppState& app,
                  const brickdjp::SessionState& state,
                  uint64_t& restorePosition) {
    const uint64_t frameCount = app.audio.frames();
    if (frameCount == 0) return false;

    constexpr std::array<double, 4> tempoRanges{{6.0, 10.0, 16.0, 100.0}};
    // BPM and grid come from the per-track cache at load time.
    app.tempoRangeIndex = std::clamp(state.tempoRangeIndex, 0, 3);
    app.tempoPercent = std::clamp(
        state.tempoPercent, -tempoRanges[static_cast<std::size_t>(app.tempoRangeIndex)],
        tempoRanges[static_cast<std::size_t>(app.tempoRangeIndex)]);
    app.masterTempo = state.masterTempo;
    app.bend = 0.0f;
    app.cuePosition = std::min(state.cuePosition, frameCount - 1);
    // Hot Cues and the loop range are restored per track from the cue cache.

    const float stretchRate = static_cast<float>(1.0 + app.tempoPercent / 100.0);
    if (!app.audio.setRate(app.masterTempo ? 1.0f : stretchRate,
                           app.masterTempo, stretchRate)) {
        app.error = "SESSION TEMPO RESTORE FAILED";
        return false;
    }

    restorePosition = std::min(state.position, frameCount - 1);
    if (!app.audio.seek(restorePosition, false)) {
        app.error = "SESSION POSITION RESTORE FAILED";
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    SDL_Log("STARTUP: application entered main");
    brickdjp::AppState app;
    if (argc > 1) {
        app.musicRoot = fs::path(argv[1]);
        std::error_code ec;
        if (!fs::is_directory(app.musicRoot, ec)) app.musicRoot = fs::current_path();
    }

    SDL_Log("STARTUP: initializing SDL");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        SDL_Log("SDL INIT FAILED: %s", SDL_GetError());
        return 1;
    }
    SDL_version sdlVersion{};
    SDL_GetVersion(&sdlVersion);
    SDL_Log("STARTUP: SDL runtime version %u.%u.%u",
            sdlVersion.major, sdlVersion.minor, sdlVersion.patch);
    SDL_Log("STARTUP: SDL initialized; video=%s audio=%s",
            SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "none",
            SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "none");
    SDL_Log("STARTUP: initializing SDL_ttf");
    if (TTF_Init() != 0) {
        SDL_Log("SDL TTF INIT FAILED: %s", TTF_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_Log("STARTUP: creating window");
    app.window = SDL_CreateWindow("BrickDJP", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  brickdjp::kWidth, brickdjp::kHeight,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!app.window) {
        SDL_Log("WINDOW FAILED: %s", SDL_GetError());
        TTF_Quit();
        SDL_Quit();
        return 1;
    }
    SDL_Log("STARTUP: creating renderer");
    const char* videoDriver = SDL_GetCurrentVideoDriver();
    const bool preferSoftware = videoDriver && std::strcmp(videoDriver, "mali") == 0 &&
                                !std::getenv("SDL_RENDER_DRIVER");
    if (preferSoftware) {
        SDL_Log("STARTUP: trying software renderer for mali video");
        app.renderer = SDL_CreateRenderer(app.window, -1, SDL_RENDERER_SOFTWARE);
        if (!app.renderer) {
            SDL_Log("STARTUP: software renderer unavailable: %s", SDL_GetError());
        }
    }
    if (!app.renderer) {
        app.renderer = SDL_CreateRenderer(app.window, -1,
                                          SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!app.renderer) {
            SDL_Log("STARTUP: accelerated renderer unavailable: %s", SDL_GetError());
        }
    }
    if (!app.renderer) app.renderer = SDL_CreateRenderer(app.window, -1, SDL_RENDERER_SOFTWARE);
    if (!app.renderer) {
        SDL_Log("RENDERER FAILED: %s", SDL_GetError());
        SDL_DestroyWindow(app.window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }
    SDL_RendererInfo rendererInfo{};
    if (SDL_GetRendererInfo(app.renderer, &rendererInfo) != 0) {
        SDL_Log("RENDERER INFO FAILED: %s", SDL_GetError());
        SDL_DestroyRenderer(app.renderer);
        SDL_DestroyWindow(app.window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }
    SDL_Log("STARTUP: renderer=%s flags=0x%x max_texture=%dx%d",
            rendererInfo.name ? rendererInfo.name : "unknown", rendererInfo.flags,
            rendererInfo.max_texture_width, rendererInfo.max_texture_height);
    if (SDL_RenderSetLogicalSize(app.renderer, brickdjp::kWidth, brickdjp::kHeight) != 0) {
        SDL_Log("RENDERER LOGICAL SIZE FAILED: %s", SDL_GetError());
        SDL_DestroyRenderer(app.renderer);
        SDL_DestroyWindow(app.window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    SDL_Log("STARTUP: loading fonts and icons");
    std::string startupError;
    if (!brickdjp::initializeUi(app, startupError)) {
        SDL_Log("%s", startupError.c_str());
        SDL_DestroyRenderer(app.renderer);
        SDL_DestroyWindow(app.window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    SDL_Log("STARTUP: opening audio device");
    if (!app.audio.open(app.error)) {
        SDL_Log("%s", app.error.c_str());
        brickdjp::shutdownUi(app);
        SDL_DestroyRenderer(app.renderer);
        SDL_DestroyWindow(app.window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }
    SDL_Log("STARTUP: starting decoder thread");
    if (!app.decoder.start(startupError)) {
        SDL_Log("%s", startupError.c_str());
        app.audio.close();
        brickdjp::shutdownUi(app);
        SDL_DestroyRenderer(app.renderer);
        SDL_DestroyWindow(app.window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    SDL_Log("STARTUP: decoder ready; checking controllers");
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            app.controller = SDL_GameControllerOpen(i);
            if (app.controller) break;
        }
    }
    if (app.musicRoot.empty()) {
        const char* home = std::getenv("HOME");
        const std::array<fs::path, 3> candidates{{
            fs::path("/userdata/roms/music"),
            home ? fs::path(home) / "Music" : fs::path(),
            fs::current_path()
        }};
        std::error_code ec;
        for (const auto& candidate : candidates) {
            if (!candidate.empty() && fs::is_directory(candidate, ec)) {
                app.musicRoot = candidate;
                break;
            }
        }
        if (app.musicRoot.empty()) app.musicRoot = fs::current_path();
    }
    app.directory = app.musicRoot;

    const fs::path sessionFile = brickdjp::defaultSessionPath();
    const fs::path runningMarker = fs::path(sessionFile).replace_extension(".running");
    std::error_code markerError;
    const bool previousRunAbnormal = fs::exists(runningMarker, markerError);
    if (previousRunAbnormal) {
        SDL_Log("STARTUP: previous run ended abnormally; session auto-load skipped");
    }
    if (!sessionFile.empty()) {
        std::error_code ec;
        fs::create_directories(sessionFile.parent_path(), ec);
        if (std::FILE* marker = std::fopen(runningMarker.string().c_str(), "w")) {
            std::fclose(marker);
        }
    }
    brickdjp::SessionState savedSession;
    const fs::path rangeFile = fs::path(sessionFile).replace_filename("tempo-range.txt");
    int savedRange = 0;
    if (!sessionFile.empty() && brickdjp::loadTempoRange(rangeFile, savedRange)) {
        app.tempoRangeIndex = savedRange;
    }
    const fs::path eqFile = fs::path(sessionFile).replace_filename("eq-settings.txt");
    if (!sessionFile.empty()) {
        brickdjp::loadEqSettings(eqFile, app.eqSettings);
        app.audio.setEqSettings(app.eqSettings);
    }
    const fs::path keyMapFile = fs::path(sessionFile).replace_filename("keymap.txt");
    if (!sessionFile.empty()) {
        brickdjp::loadKeyMap(keyMapFile, app.keyMap);
    }
    const fs::path dacKeepAliveFile =
        fs::path(sessionFile).replace_filename("dac-keep-alive.txt");
    if (!sessionFile.empty()) {
        brickdjp::loadDacKeepAlive(dacKeepAliveFile, app.dacKeepAlive);
        app.audio.setDacKeepAlive(app.dacKeepAlive);
    }
    const fs::path themeFile = fs::path(sessionFile).replace_filename("theme.txt");
    int savedTheme = 0;
    if (!sessionFile.empty() && brickdjp::loadThemeIndex(themeFile, savedTheme)) {
        app.themeIndex = savedTheme;
    }
    if (!sessionFile.empty()) {
        app.detailAnalyzer.setCacheDirectory(sessionFile.parent_path() / "waveform-cache");
        app.bpmCacheDirectory = sessionFile.parent_path() / "bpm-cache";
        app.cueCacheDirectory = sessionFile.parent_path() / "cue-cache";
        app.browserHistoryFile = sessionFile.parent_path() / "browser.state";
        std::string browserError;
        if (!brickdjp::loadBrowserHistory(app.browserHistoryFile, app.browserHistory,
                                          browserError) && !browserError.empty()) {
            app.error = browserError;
            SDL_Log("%s", browserError.c_str());
        }
        if (!app.browserHistory.lastDirectory.empty())
            app.directory = app.browserHistory.lastDirectory;
    }
    std::string sessionError;
    uint64_t restoreRequestId = 0;
    uint64_t restorePosition = 0;
    bool resumeRestoredPlayback = false;
    SDL_JoystickID startController = -1;
    SDL_JoystickID selectController = -1;
    brickdjp::ExitHold exitHold;
    if (previousRunAbnormal) {
        app.status = "PREVIOUS RUN ENDED ABNORMALLY - SESSION NOT RESTORED";
    } else if (brickdjp::loadSessionState(sessionFile, savedSession, sessionError)) {
        if (brickdjp::loadTrack(app, savedSession.trackPath)) {
            restoreRequestId = app.pendingLoadRequestId;
        } else {
            SDL_Log("SESSION RESTORE REQUEST FAILED: %s", app.loadFailure.c_str());
        }
    } else if (!sessionError.empty()) {
        app.error = sessionError;
        SDL_Log("%s", sessionError.c_str());
    }

    SDL_Log("STARTUP: entering event loop");
    auto nextSessionSave = std::chrono::steady_clock::now() +
                           std::chrono::seconds(1);
    auto nextMemoryLog = std::chrono::steady_clock::now();
    Uint32 frameMsMax = 0;
    Uint64 frameMsTotal = 0;
    Uint32 frameCount = 0;
    Uint32 eventAgeMaxMs = 0;
    Uint32 latencyLogAtMs = SDL_GetTicks();
    // Pump input before and after the frame's heavy work so a
    // button press never waits a full render+save cycle. On the
    // mali software renderer a frame can exceed 16 ms, which is
    // directly audible as Hot Cue / tap latency.
    auto pumpEvents = [&]() {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) app.running = false;
            else if (event.type == SDL_WINDOWEVENT &&
                     event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                brickdjp::resetInputState(app);
                startController = -1;
                selectController = -1;
                exitHold.update(false, false, SDL_GetTicks());
            }
            else if (event.type == SDL_KEYDOWN) brickdjp::handleKeyDown(app, event.key);
            else if (event.type == SDL_KEYUP) brickdjp::handleKeyUp(app, event.key);
            else if (event.type == SDL_CONTROLLERBUTTONDOWN) {
                const auto button =
                    static_cast<SDL_GameControllerButton>(event.cbutton.button);
                if (button == SDL_CONTROLLER_BUTTON_START) {
                    startController = event.cbutton.which;
                } else if (button == SDL_CONTROLLER_BUTTON_BACK) {
                    selectController = event.cbutton.which;
                }
                brickdjp::handleControllerButton(
                    app, button, true, event.cbutton.timestamp);
                exitHold.update(startController >= 0 && startController == selectController,
                                app.functionDown, event.cbutton.timestamp);
            } else if (event.type == SDL_CONTROLLERBUTTONUP) {
                const auto button =
                    static_cast<SDL_GameControllerButton>(event.cbutton.button);
                if (button == SDL_CONTROLLER_BUTTON_START &&
                    startController == event.cbutton.which) {
                    startController = -1;
                } else if (button == SDL_CONTROLLER_BUTTON_BACK &&
                           selectController == event.cbutton.which) {
                    selectController = -1;
                }
                brickdjp::handleControllerButton(
                    app, button, false, event.cbutton.timestamp);
                exitHold.update(startController >= 0 && startController == selectController,
                                app.functionDown, event.cbutton.timestamp);
            } else if (event.type == SDL_CONTROLLERDEVICEREMOVED) {
                if (startController == event.cdevice.which) startController = -1;
                if (selectController == event.cdevice.which) selectController = -1;
                exitHold.update(false, false, SDL_GetTicks());
                brickdjp::resetInputState(app);
            } else if (event.type == SDL_CONTROLLERAXISMOTION) {
                brickdjp::handleControllerAxis(app, event.caxis);
            } else if (event.type == SDL_CONTROLLERDEVICEADDED &&
                       !app.controller && SDL_IsGameController(event.cdevice.which)) {
                app.controller = SDL_GameControllerOpen(event.cdevice.which);
            }
        }
        if (startController >= 0 && startController == selectController &&
            brickdjp::findInputBinding(brickdjp::SelectModifier,
                                       brickdjp::InputButton::Start) &&
            exitHold.update(true, app.functionDown, SDL_GetTicks())) {
            app.running = false;
        }
    };
    app.inputPump = pumpEvents;
    Uint32 lastRenderMs = 0;
    while (app.running) {
        const Uint32 frameStarted = SDL_GetTicks();
        pumpEvents();
        if (std::chrono::steady_clock::now() >= nextMemoryLog) {
            nextMemoryLog += std::chrono::seconds(1);
            const brickdjp::MemoryStatus memory = brickdjp::readMemoryStatus();
            SDL_Log("MEM: VmRSS=%llu kB VmHWM=%llu kB",
                    static_cast<unsigned long long>(memory.rssKiB),
                    static_cast<unsigned long long>(memory.peakRssKiB));
        }
        brickdjp::updateTrackLoader(app);
        if (app.browsing) brickdjp::pollBrowser(app);
        if (restoreRequestId != 0 && app.pendingLoadRequestId == 0) {
            if (app.trackPath == savedSession.trackPath)
                brickdjp::migrateLegacySessionCues(app, savedSession);
            if (app.trackPath == savedSession.trackPath &&
                applySession(app, savedSession, restorePosition)) {
                resumeRestoredPlayback = savedSession.wasPlaying;
                app.status = "SESSION RESTORED";
            } else if (app.trackPath != savedSession.trackPath) {
                SDL_Log("SESSION RESTORE TRACK LOAD FAILED: %s", app.loadFailure.c_str());
            }
            restoreRequestId = 0;
        }
        if (resumeRestoredPlayback &&
            app.audio.position() == restorePosition &&
            app.audio.ringAvailableBlocks() > 0) {
            if (app.audio.play()) {
                resumeRestoredPlayback = false;
            } else {
                app.error = "SESSION PLAYBACK RESTORE FAILED";
                app.status = "SESSION RESTORE ERROR";
                resumeRestoredPlayback = false;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (app.tempoRangeIndex != savedRange && !sessionFile.empty()) {
            std::string rangeError;
            if (!brickdjp::saveTempoRange(rangeFile, app.tempoRangeIndex, rangeError)) {
                SDL_Log("%s", rangeError.c_str());
            }
            savedRange = app.tempoRangeIndex;
        }
        if (app.themeIndex != savedTheme && !sessionFile.empty()) {
            std::string themeError;
            if (!brickdjp::saveThemeIndex(themeFile, app.themeIndex, themeError)) {
                SDL_Log("%s", themeError.c_str());
            }
            savedTheme = app.themeIndex;
        }
        if (app.eqDirty && SDL_GetTicks() - app.eqDirtyAtMs >= 300U &&
            !sessionFile.empty()) {
            std::string eqError;
            if (brickdjp::saveEqSettings(eqFile, app.eqSettings, eqError)) {
                app.eqDirty = false;
            } else {
                app.error = eqError;
                SDL_Log("%s", eqError.c_str());
                app.eqDirtyAtMs = SDL_GetTicks();
            }
        }
        if (app.keyMapDirty && SDL_GetTicks() - app.keyMapDirtyAtMs >= 300U &&
            !sessionFile.empty()) {
            std::string keyMapError;
            if (brickdjp::saveKeyMap(keyMapFile, app.keyMap, keyMapError)) {
                app.keyMapDirty = false;
            } else {
                app.error = keyMapError;
                SDL_Log("%s", keyMapError.c_str());
                app.keyMapDirtyAtMs = SDL_GetTicks();
            }
        }
        if (app.dacKeepAliveDirty && !sessionFile.empty()) {
            std::string keepAliveError;
            if (brickdjp::saveDacKeepAlive(dacKeepAliveFile, app.dacKeepAlive,
                                           keepAliveError)) {
                app.dacKeepAliveDirty = false;
            } else {
                app.error = keepAliveError;
                SDL_Log("%s", keepAliveError.c_str());
                app.dacKeepAliveDirty = false;
            }
        }
        if (app.bpmModel.dirty && SDL_GetTicks() - app.bpmDirtyAtMs >= 500U) {
            brickdjp::flushBpm(app);
        }
        if (app.cuesDirty && SDL_GetTicks() - app.cuesDirtyAtMs >= 500U) {
            brickdjp::flushCues(app);
        }
        brickdjp::retryCueSaves(app, SDL_GetTicks());
        if (app.browserHistoryDirty &&
            SDL_GetTicks() - app.browserHistoryDirtyAtMs >= 500U)
            brickdjp::saveBrowserState(app);
        if (now >= nextSessionSave) {
            if (!app.trackPath.empty()) {
                const brickdjp::SessionState current = captureSession(app);
                std::string saveError;
                if (!brickdjp::saveSessionState(sessionFile, current, saveError)) {
                    app.error = saveError;
                    SDL_Log("%s", saveError.c_str());
                    nextSessionSave = now + std::chrono::seconds(5);
                } else {
                    nextSessionSave = now + std::chrono::seconds(1);
                }
            } else {
                nextSessionSave = now + std::chrono::seconds(1);
            }
        }

        brickdjp::updateInputRepeat(app, SDL_GetTicks());
        // Cap rendering at about 30 fps; between renders, loop back
        // to pump input every few ms instead of blocking on draw.
        if (SDL_GetTicks() - lastRenderMs >= 33U) {
            lastRenderMs = SDL_GetTicks();
            brickdjp::renderFrame(app);
        } else {
            SDL_Delay(2);
        }
        pumpEvents();
        {
            const Uint32 frameMs = SDL_GetTicks() - frameStarted;
            frameMsMax = std::max(frameMsMax, frameMs);
            frameMsTotal += frameMs;
            ++frameCount;
            if (SDL_GetTicks() - latencyLogAtMs >= 5000U && frameCount > 0) {
                SDL_Log("LATENCY frame_ms_avg=%.1f frame_ms_max=%u event_age_max_ms=%u",
                        static_cast<double>(frameMsTotal) / frameCount,
                        frameMsMax, eventAgeMaxMs);
                latencyLogAtMs = SDL_GetTicks();
                frameMsMax = 0;
                frameMsTotal = 0;
                frameCount = 0;
                eventAgeMaxMs = 0;
            }
        }
        if ((rendererInfo.flags & SDL_RENDERER_PRESENTVSYNC) == 0) {
            const Uint32 elapsed = SDL_GetTicks() - frameStarted;
            if (elapsed < 16) SDL_Delay(16 - elapsed);
        }
    }

    if (!app.trackPath.empty()) {
        const brickdjp::SessionState current = captureSession(app);
        if (!brickdjp::saveSessionState(sessionFile, current, sessionError)) {
            SDL_Log("%s", sessionError.c_str());
        }
    }
    if (!sessionFile.empty()) {
        std::string saveError;
        if (!brickdjp::saveTempoRange(rangeFile, app.tempoRangeIndex, saveError))
            SDL_Log("%s", saveError.c_str());
        if (!brickdjp::saveThemeIndex(themeFile, app.themeIndex, saveError))
            SDL_Log("%s", saveError.c_str());
        if (!brickdjp::saveEqSettings(eqFile, app.eqSettings, saveError))
            SDL_Log("%s", saveError.c_str());
        if (!brickdjp::saveKeyMap(keyMapFile, app.keyMap, saveError))
            SDL_Log("%s", saveError.c_str());
        if (!brickdjp::saveDacKeepAlive(dacKeepAliveFile, app.dacKeepAlive,
                                        saveError))
            SDL_Log("%s", saveError.c_str());
    }
    brickdjp::flushBpm(app);
    app.browserHistoryDirty = true;
    brickdjp::saveBrowserState(app);
    brickdjp::flushCues(app);
    brickdjp::retryCueSaves(app, SDL_GetTicks(), true);
    app.decoder.stop();
    app.audio.close();
    if (app.controller) SDL_GameControllerClose(app.controller);
    brickdjp::shutdownUi(app);
    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    TTF_Quit();
    SDL_Quit();
    std::error_code removeError;
    fs::remove(runningMarker, removeError);
    return 0;
}
