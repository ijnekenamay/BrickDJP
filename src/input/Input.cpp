#include "input/Input.h"

#include "core/GridRefine.h"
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
                      (1.0 + static_cast<double>(app.bend + app.stickBend)),
                      0.01, 2.0);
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
    const float bendRate = 1.0f + app.bend + app.stickBend;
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
    if (changed) {
        if (app.bpmModel.tap.active()) {
            app.bpmModel.tap.reset();
            app.status = "TAP RESET: TEMPO CHANGED";
        }
        updateRate(app);
    }
}

void setTempoRange(AppState& app, int index) {
    const int count = static_cast<int>(kTempoRanges.size());
    app.tempoRangeIndex = ((index % count) + count) % count;
    const double range = tempoRange(app);
    app.tempoPercent = std::clamp(app.tempoPercent, -range, range);
    updateRate(app);
    app.status = "TEMPO RANGE CHANGED";
}

void cycleTempoRange(AppState& app) {
    setTempoRange(app, app.tempoRangeIndex + 1);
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

// Snap a tap position to the nearest real onset in the detail waveform
// (+/-90 ms). Human tap jitter and output latency then stop polluting
// the BPM and grid phase; the tap only has to land near the beat.
bool snapTapToOnset(const AppState& app, int64_t& position) {
    if (!app.detailWaveform || app.detailWaveform->empty()) return false;
    const auto& points = *app.detailWaveform;
    constexpr double framesPerPoint =
        kAudioRate / static_cast<double>(kDetailPointsPerSecond);
    constexpr int64_t windowPoints = 36;  // ~120 ms each side
    const int64_t center = static_cast<int64_t>(
        static_cast<double>(position) / framesPerPoint);
    const int64_t first = std::max<int64_t>(2, center - windowPoints);
    const int64_t last = std::min<int64_t>(
        static_cast<int64_t>(points.size()) - 1, center + windowPoints);
    double bestScore = 0.0;
    int64_t bestIndex = -1;
    for (int64_t i = first; i <= last; ++i) {
        const auto& now = points[static_cast<std::size_t>(i)];
        const auto& before = points[static_cast<std::size_t>(i - 2)];
        const double score =
            std::max(0, static_cast<int>(now.low) - before.low) +
            0.5 * std::max(0, static_cast<int>(now.mid) - before.mid) +
            0.25 * std::max(0, static_cast<int>(now.high) - before.high);
        if (score > bestScore) {
            bestScore = score;
            bestIndex = i;
        }
    }
    if (bestIndex < 0 || bestScore < 14.0) return false;
    position = static_cast<int64_t>(
        static_cast<double>(bestIndex) * framesPerPoint);
    return true;
}

void tapTempo(AppState& app, uint32_t eventMs) {
    if (app.bend != 0.0f || app.stickBend != 0.0f) {
        app.status = "TAP DISABLED WHILE BENDING";
        return;
    }
    std::optional<int64_t> position;
    bool snapped = false;
    if (app.audio.playing()) {
        position = tapSongPosition(currentPosition(app), SDL_GetTicks(), eventMs,
                                   effectiveRate(app), app.latencyOffsetMs);
        snapped = snapTapToOnset(app, *position);
    }
    const auto result = app.bpmModel.tapAt(eventMs, position, app.tempoPercent,
                                           static_cast<int64_t>(app.cuePosition),
                                           snapped);
    if (result.updated) {
        bool refined = false;
        if (result.confirmed && app.detailWaveform &&
            !app.detailWaveform->empty()) {
            const auto& points = *app.detailWaveform;
            std::vector<float> onset(points.size(), 0.0f);
            for (std::size_t i = 2; i < points.size(); ++i) {
                onset[i] = std::max(0, static_cast<int>(points[i].low) -
                                           points[i - 2].low) +
                           0.5f * std::max(0, static_cast<int>(points[i].mid) -
                                                  points[i - 2].mid);
            }
            const auto grid = refineGrid(
                onset, kAudioRate / static_cast<double>(kDetailPointsPerSecond),
                app.bpmModel.bpm, static_cast<double>(app.bpmModel.phase));
            if (grid.refined) {
                app.bpmModel.bpm = grid.bpm;
                app.bpmModel.phase = static_cast<int64_t>(grid.phaseFrames);
                app.bpmModel.dirty = true;
                refined = true;
            }
        }
        syncBpm(app);
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "TAP BPM %s  +/-%d MS%s",
                      result.confirmed ? "SET" : "(PROVISIONAL)",
                      static_cast<int>(result.spreadMs + 0.5),
                      refined ? "  GRID" : (result.snappedUsed ? "  SNAP" : ""));
        app.status = buffer;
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
        const int64_t corrected = static_cast<int64_t>(currentPosition(app)) -
            static_cast<int64_t>(app.latencyOffsetMs) * 48;
        cue = static_cast<int64_t>(quantizedPosition(
            app, static_cast<uint64_t>(std::max<int64_t>(0, corrected))));
        updateWarmTargets(app);
        markCuesDirty(app);
        app.status = "HOT CUE STORED";
    } else {
        setPosition(app, static_cast<uint64_t>(cue), true);
        app.status = "HOT CUE " + std::string(1, static_cast<char>('A' + slot)) + " GO";
    }
}

void returnToStart(AppState& app) {
    if (!app.audio.frames()) return;
    const uint64_t target = app.bpmModel.set
        ? static_cast<uint64_t>(std::max<int64_t>(0, app.bpmModel.phase))
        : app.cuePosition;
    setPosition(app, target, app.audio.playing());
    app.status = "RETURN TO START";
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


void clampListSelection(int& selected, int& offset, int count) {
    if (count <= 0) {
        selected = 0;
        offset = 0;
        return;
    }
    selected = std::clamp(selected, 0, count - 1);
    offset = browserScrollOffset(selected, offset, count, browserVisibleRows());
}

bool refreshPlaylists(AppState& app) {
    std::string error;
    if (!listPlaylists(app.musicRoot, app.playlists, error)) {
        app.error = error;
        SDL_Log("%s", error.c_str());
        return false;
    }
    app.error.clear();
    clampListSelection(app.playlistSelected, app.playlistOffset,
                       static_cast<int>(app.playlists.size()));
    return true;
}

void openPlaylist(AppState& app, Playlist playlist) {
    app.currentPlaylist = std::move(playlist);
    app.lastPlaylistPath = app.currentPlaylist.path;
    app.playlistTrackSelected = 0;
    app.playlistTrackOffset = 0;
    app.playlistMoveMode = false;
    app.browserMode = BrowserMode::PlaylistTracks;
    app.browsing = true;
    app.settingsOpen = false;
    app.error.clear();
}

bool openPlaylistFile(AppState& app, const fs::path& path) {
    Playlist playlist;
    std::string error;
    if (!loadPlaylist(path, playlist, error)) {
        app.error = error;
        app.status = "PLAYLIST LOAD FAILED";
        SDL_Log("%s: %s", error.c_str(), path.u8string().c_str());
        return false;
    }
    openPlaylist(app, std::move(playlist));
    return true;
}

void openPlaylists(AppState& app) {
    refreshPlaylists(app);
    if (!app.lastPlaylistPath.empty()) {
        for (int i = 0; i < static_cast<int>(app.playlists.size()); ++i) {
            if (app.playlists[static_cast<std::size_t>(i)].path ==
                app.lastPlaylistPath) {
                app.playlistSelected = i;
                break;
            }
        }
        clampListSelection(app.playlistSelected, app.playlistOffset,
                           static_cast<int>(app.playlists.size()));
    }
    app.browserMode = BrowserMode::Playlists;
    app.browsing = true;
    app.settingsOpen = false;
}

bool saveCurrentPlaylist(AppState& app, const char* status) {
    std::string error;
    if (!savePlaylist(app.currentPlaylist, error)) {
        app.error = error;
        app.status = "PLAYLIST SAVE FAILED";
        SDL_Log("%s: %s", error.c_str(),
                app.currentPlaylist.path.u8string().c_str());
        return false;
    }
    app.error.clear();
    app.status = status;
    app.lastPlaylistPath = app.currentPlaylist.path;
    for (Playlist& playlist : app.playlists) {
        if (playlist.path == app.currentPlaylist.path) {
            playlist = app.currentPlaylist;
            break;
        }
    }
    return true;
}

bool createAndOpenPlaylist(AppState& app) {
    Playlist playlist;
    std::string error;
    if (!createPlaylist(app.musicRoot, playlist, error)) {
        app.error = error;
        app.status = "PLAYLIST CREATE FAILED";
        SDL_Log("%s", error.c_str());
        return false;
    }
    refreshPlaylists(app);
    openPlaylist(app, std::move(playlist));
    app.status = "PLAYLIST CREATED";
    return true;
}

void beginAddToPlaylist(AppState& app, const fs::path& track) {
    app.pendingAddTrack = track;
    refreshPlaylists(app);
    app.addPlaylistSelected = 0;
    for (int i = 0; i < static_cast<int>(app.playlists.size()); ++i) {
        if (app.playlists[static_cast<std::size_t>(i)].path ==
            app.lastPlaylistPath) {
            app.addPlaylistSelected = i + 1;  // row 0 creates a playlist
            break;
        }
    }
    clampListSelection(app.addPlaylistSelected, app.addPlaylistOffset,
                       static_cast<int>(app.playlists.size()) + 1);
    app.browserMode = BrowserMode::AddToPlaylist;
    app.error.clear();
}

bool addPendingTrack(AppState& app, Playlist playlist) {
    PlaylistEntry entry;
    entry.path = app.pendingAddTrack;
    entry.title = entry.path.stem().u8string();
    playlist.entries.push_back(std::move(entry));
    std::string error;
    if (!savePlaylist(playlist, error)) {
        app.error = error;
        app.status = "PLAYLIST SAVE FAILED";
        SDL_Log("%s: %s", error.c_str(), playlist.path.u8string().c_str());
        return false;
    }
    app.lastPlaylistPath = playlist.path;
    app.currentPlaylist = playlist;
    app.pendingAddTrack.clear();
    app.browserMode = BrowserMode::Files;
    app.error.clear();
    app.status = "ADDED TO " + playlist.name;
    refreshPlaylists(app);
    return true;
}

void confirmAddToPlaylist(AppState& app) {
    if (app.addPlaylistSelected == 0) {
        Playlist playlist;
        std::string error;
        if (!createPlaylist(app.musicRoot, playlist, error)) {
            app.error = error;
            app.status = "PLAYLIST CREATE FAILED";
            SDL_Log("%s", error.c_str());
            return;
        }
        addPendingTrack(app, std::move(playlist));
        return;
    }
    const int index = app.addPlaylistSelected - 1;
    if (index < 0 || index >= static_cast<int>(app.playlists.size())) return;
    addPendingTrack(app, app.playlists[static_cast<std::size_t>(index)]);
}

void removePlaylistTrack(AppState& app) {
    if (app.currentPlaylist.entries.empty()) return;
    const int index = std::clamp(
        app.playlistTrackSelected, 0,
        static_cast<int>(app.currentPlaylist.entries.size()) - 1);
    app.currentPlaylist.entries.erase(
        app.currentPlaylist.entries.begin() + index);
    app.playlistMoveMode = false;
    clampListSelection(app.playlistTrackSelected, app.playlistTrackOffset,
                       static_cast<int>(app.currentPlaylist.entries.size()));
    saveCurrentPlaylist(app, "REMOVED FROM PLAYLIST");
}

void movePlaylistTrack(AppState& app, int direction) {
    const int count = static_cast<int>(app.currentPlaylist.entries.size());
    const int next = app.playlistTrackSelected + direction;
    if (count == 0 || next < 0 || next >= count) return;
    std::swap(app.currentPlaylist.entries[
                  static_cast<std::size_t>(app.playlistTrackSelected)],
              app.currentPlaylist.entries[static_cast<std::size_t>(next)]);
    app.playlistTrackSelected = next;
    clampListSelection(app.playlistTrackSelected, app.playlistTrackOffset, count);
    saveCurrentPlaylist(app, "PLAYLIST REORDERED");
}

void loadPlaylistTrack(AppState& app) {
    if (app.currentPlaylist.entries.empty()) return;
    const PlaylistEntry& entry = app.currentPlaylist.entries[
        static_cast<std::size_t>(std::clamp(
            app.playlistTrackSelected, 0,
            static_cast<int>(app.currentPlaylist.entries.size()) - 1))];
    std::error_code ec;
    if (!fs::is_regular_file(entry.path, ec)) {
        app.error = "TRACK NOT FOUND";
        app.status = "PLAYLIST TRACK IS MISSING";
        return;
    }
    if (loadTrack(app, entry.path)) {
        resetInputState(app);
        app.browsing = false;
        app.settingsOpen = false;
    }
}

constexpr int kSettingsItemCount = 13;
constexpr int kKeyMapVisibleRows = 8;


void applyEq(AppState& app) {
    sanitizeEqSettings(app.eqSettings);
    app.audio.setEqSettings(app.eqSettings);
    app.eqDirty = true;
    app.eqDirtyAtMs = SDL_GetTicks();
}

void ensureUserEq(AppState& app) {
    if (app.eqSettings.preset == EqPreset::User) return;
    const EqActiveSettings active = activeEqSettings(app.eqSettings);
    app.eqSettings.userBands = active.bands;
    app.eqSettings.userOverallGainDb = active.overallGainDb;
    app.eqSettings.preset = EqPreset::User;
}

void applyTestSignal(AppState& app) {
    app.testSignal.levelDb = std::clamp(
        app.testSignal.levelDb, -60.0f,
        testSignalMaxLevelDb(app.testSignal.type));
    app.audio.setTestSignalSettings(app.testSignal);
}

void stopTestSignal(AppState& app) {
    app.testSignal.enabled = false;
    app.testSignalUiActive = false;
    applyTestSignal(app);
}

void openTuner(AppState& app) {
    app.tunerReturnSettings = app.settingsOpen;
    app.tunerReturnBrowsing = app.browsing;
    app.settingsOpen = false;
    app.browsing = false;
    app.tunerOpen = true;
    app.tunerMessage.clear();
    resetInputState(app);
    app.tunerOpen = true;
}

void closeTuner(AppState& app) {
    stopTestSignal(app);
    app.tunerOpen = false;
    app.tunerHold.release();
    app.tunerResetHolding = false;
    app.settingsOpen = app.tunerReturnSettings;
    app.browsing = app.tunerReturnSettings ? false : app.tunerReturnBrowsing;
    resetInputState(app);
    app.settingsOpen = app.tunerReturnSettings;
    app.browsing = app.tunerReturnSettings ? false : app.tunerReturnBrowsing;
}

void adjustEq(AppState& app, int kind, int direction, int multiplier = 1) {
    ensureUserEq(app);
    EqBand& band = app.eqSettings.userBands[
        static_cast<std::size_t>(std::clamp(app.tunerSelectedBand, 0, 4))];
    if (kind == 0) {
        band.gainDb = std::clamp(band.gainDb + direction * 0.5f * multiplier,
                                 -12.0f, 12.0f);
        if (std::abs(band.gainDb) < 0.01f) band.gainDb = 0.0f;
    } else if (kind == 1) {
        band.frequency *= std::pow(2.0f, direction * multiplier / 12.0f);
    } else if (kind == 2) {
        band.q *= std::pow(1.12201845f, static_cast<float>(direction * multiplier));
    } else {
        app.eqSettings.userOverallGainDb = std::clamp(
            app.eqSettings.userOverallGainDb + direction * 0.5f * multiplier,
            -12.0f, 0.0f);
    }
    clampEqBand(static_cast<std::size_t>(app.tunerSelectedBand), band);
    applyEq(app);
}

void startTunerHold(AppState& app, int kind, int direction) {
    adjustEq(app, kind, direction);
    app.tunerHoldKind = kind;
    app.tunerHold.press(direction, SDL_GetTicks());
}

void cycleEqPreset(AppState& app, int direction) {
    int preset = (static_cast<int>(app.eqSettings.preset) + direction + 4) % 4;
    app.eqSettings.preset = static_cast<EqPreset>(preset);
    app.tunerMessage = std::string("PRESET ") + eqPresetName(app.eqSettings.preset);
    applyEq(app);
}

void toggleTestSignal(AppState& app) {
    if (app.testSignalUiActive) {
        stopTestSignal(app);
        app.tunerMessage = "TEST SIGNAL STOPPED";
        return;
    }
    if (app.audio.playing()) {
        app.tunerMessage = "STOP THE TRACK BEFORE TEST SIGNAL";
        return;
    }
    app.testSignal.enabled = true;
    app.testSignalUiActive = true;
    app.testSignalStartedAtMs = SDL_GetTicks();
    applyTestSignal(app);
    app.tunerMessage = std::string(testSignalTypeName(app.testSignal.type)) +
                       " STARTED - AUTO STOP 60 SEC";
}

void cycleTestType(AppState& app) {
    app.testSignal.type = static_cast<TestSignalType>(
        (static_cast<int>(app.testSignal.type) + 1) % 4);
    if (app.testSignal.type == TestSignalType::WhiteNoise &&
        app.testSignal.levelDb > -24.0f) {
        app.testSignal.levelDb = -24.0f;
    }
    applyTestSignal(app);
    app.tunerMessage = testSignalTypeName(app.testSignal.type);
}

void cycleTestChannel(AppState& app) {
    app.testSignal.channel = static_cast<TestSignalChannel>(
        (static_cast<int>(app.testSignal.channel) + 1) % 4);
    applyTestSignal(app);
    app.tunerMessage = testSignalChannelName(app.testSignal.channel);
}

void adjustTestStick(AppState& app, bool vertical, int direction) {
    const uint32_t now = SDL_GetTicks();
    if (now - app.tunerStickLastMs < 90U) return;
    app.tunerStickLastMs = now;
    if (vertical) {
        app.testSignal.levelDb += direction * 0.5f;
    } else if (app.testSignal.type == TestSignalType::Sine) {
        app.testSignal.sineFrequency = std::clamp(
            app.testSignal.sineFrequency *
                std::pow(2.0f, direction / 12.0f),
            20.0f, 20000.0f);
    } else if (app.testSignal.type == TestSignalType::Sweep) {
        static constexpr float speeds[] = {5.0f, 10.0f, 20.0f, 30.0f, 60.0f};
        int index = 2;
        for (int i = 0; i < 5; ++i)
            if (std::abs(app.testSignal.sweepSeconds - speeds[i]) < 0.1f)
                index = i;
        index = std::clamp(index + direction, 0, 4);
        app.testSignal.sweepSeconds = speeds[index];
    } else {
        return;
    }
    applyTestSignal(app);
}

int keyMapRowCount() {
    int count = 1;  // RESET DEFAULTS row
    for (const auto& binding : kInputMap)
        if (keyActionRemappable(binding.action)) ++count;
    return count;
}

InputAction keyMapActionAt(int row) {
    for (const auto& binding : kInputMap) {
        if (!keyActionRemappable(binding.action)) continue;
        if (row-- == 0) return binding.action;
    }
    return InputAction::None;
}

void markKeyMapDirty(AppState& app) {
    app.keyMapDirty = true;
    app.keyMapDirtyAtMs = SDL_GetTicks();
}

void captureKeyBinding(AppState& app, uint8_t modifiers, InputButton button) {
    const InputAction action = keyMapActionAt(app.keyMapSelected);
    if (action == InputAction::None) return;
    const InputAction swapped =
        assignKeyBinding(app.keyMap, action, modifiers, button);
    app.keyMapListening = false;
    app.keyMapL2Down = false;
    app.keyMapL2Used = false;
    markKeyMapDirty(app);
    const KeyBinding* binding = findActionBinding(app.keyMap, action);
    app.keyMapMessage = std::string(inputActionName(action)) + " -> " +
                        (binding ? keyBindingLabel(*binding) : "?");
    if (swapped != InputAction::None)
        app.keyMapMessage +=
            std::string("  (SWAPPED WITH ") + inputActionName(swapped) + ")";
}

void resetKeyBinding(AppState& app) {
    const InputAction action = keyMapActionAt(app.keyMapSelected);
    if (action == InputAction::None) return;
    const KeyMap defaults = defaultKeyMap();
    const KeyBinding* fallback = findActionBinding(defaults, action);
    if (!fallback) return;
    captureKeyBinding(app, fallback->modifiers, fallback->button);
}

void openSettings(AppState& app) {
    app.settingsReturnBrowsing = app.browsing;
    app.settingsOpen = true;
    app.settingsPage = SettingsPage::Main;
    app.quitHolding = false;
    resetInputState(app);
    // resetInputState clears held controls but must not close the page.
    app.settingsOpen = true;
}

void closeSettings(AppState& app) {
    app.keyMapListening = false;
    app.settingsOpen = false;
    app.settingsPage = SettingsPage::Main;
    app.quitHolding = false;
    app.browsing = app.settingsReturnBrowsing;
    resetInputState(app);
    app.browsing = app.settingsReturnBrowsing;
}

void settingsAdjust(AppState& app, int direction) {
    switch (app.settingsSelected) {
        case 3: changeTheme(app, direction); break;
        case 4: setTempoRange(app, app.tempoRangeIndex + direction); break;
        case 5:
            app.quantize = !app.quantize;
            app.status = app.quantize ? "QUANTIZE ON" : "QUANTIZE OFF";
            break;
        case 6: toggleMasterTempo(app); break;
        case 9:
            app.multiResStretch = !app.multiResStretch;
            app.audio.setMultiResStretch(app.multiResStretch);
            app.status = app.multiResStretch
                ? "MULTI-RES STRETCH ON (CPU+)"
                : "MULTI-RES STRETCH OFF";
            break;
        case 10:
            app.dacKeepAlive = (app.dacKeepAlive + (direction > 0 ? 1 : 2)) % 3;
            app.audio.setDacKeepAlive(app.dacKeepAlive);
            app.dacKeepAliveDirty = true;
            app.status = app.dacKeepAlive == 0 ? "DAC KEEP ALIVE OFF"
                : app.dacKeepAlive == 1 ? "DAC KEEP ALIVE LOW"
                                        : "DAC KEEP ALIVE HIGH";
            break;
        case 11:
            app.latencyOffsetMs = std::clamp(
                app.latencyOffsetMs + direction * 5, -50, 50);
            app.status = "LATENCY OFFSET " +
                         std::to_string(app.latencyOffsetMs) + " MS";
            break;
        default: break;
    }
}

void settingsActivate(AppState& app) {
    switch (app.settingsSelected) {
        case 0:
            app.settingsOpen = false;
            openPlaylists(app);
            break;
        case 1: openTuner(app); break;
        case 2:
            app.settingsPage = SettingsPage::KeyMap;
            app.keyMapListening = false;
            app.keyMapMessage.clear();
            break;
        case 3:
        case 4:
        case 5:
        case 6:
        case 9:
        case 10:
            settingsAdjust(app, 1);
            break;
        case 7: app.settingsPage = SettingsPage::Help; break;
        case 8: app.settingsPage = SettingsPage::About; break;
        default: break;  // Quit requires holding A.
    }
}

void listStep(AppState& app, int direction) {
    if (app.settingsOpen) {
        if (app.settingsPage == SettingsPage::KeyMap) {
            if (app.keyMapListening) return;
            app.keyMapSelected = std::clamp(
                app.keyMapSelected + direction, 0, keyMapRowCount() - 1);
            app.keyMapOffset = browserScrollOffset(
                app.keyMapSelected, app.keyMapOffset, keyMapRowCount(),
                kKeyMapVisibleRows);
            return;
        }
        if (app.settingsPage != SettingsPage::Main) return;
        app.settingsSelected = std::clamp(app.settingsSelected + direction, 0,
                                          kSettingsItemCount - 1);
        app.quitHolding = false;
        return;
    }
    if (!app.browsing) return;
    switch (app.browserMode) {
        case BrowserMode::Files:
            browseStep(app, direction);
            break;
        case BrowserMode::Playlists:
            app.playlistSelected += direction;
            clampListSelection(app.playlistSelected, app.playlistOffset,
                               static_cast<int>(app.playlists.size()));
            break;
        case BrowserMode::PlaylistTracks:
            if (app.playlistMoveMode) {
                movePlaylistTrack(app, direction > 0 ? 1 : -1);
            } else {
                app.playlistTrackSelected += direction;
                clampListSelection(
                    app.playlistTrackSelected, app.playlistTrackOffset,
                    static_cast<int>(app.currentPlaylist.entries.size()));
            }
            break;
        case BrowserMode::AddToPlaylist:
            app.addPlaylistSelected += direction;
            clampListSelection(app.addPlaylistSelected, app.addPlaylistOffset,
                               static_cast<int>(app.playlists.size()) + 1);
            break;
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
    } else if (selected.playlist) {
        rememberBrowser(app);
        openPlaylistFile(app, path);
    } else if (load) {
        rememberBrowser(app);
        loadTrack(app, path);
        resetInputState(app);
        app.browsing = false;  // return to the deck at once; errors show there
        app.settingsOpen = false;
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
    app.dpadHoldFine = false;
    const uint32_t now = SDL_GetTicks();
    const int sign = up ? -1 : 1;  // browser: up moves toward row 0
    if (app.browsing || app.settingsOpen) {
        listStep(app, sign);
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
    app.leftTriggerUsed = false;
    app.rightTriggerDown = false;
    app.rightTriggerUsed = false;
    app.activeDeckActions.fill(InputAction::None);
    app.dpadHoldFine = false;
    app.keyMapListening = false;
    app.keyMapL2Down = false;
    app.keyMapL2Used = false;
    app.functionDown = false;
    app.shiftDown = false;
    app.selectDown = false;
    app.selectCycles = false;
    app.startDown = false;
    app.rightStickLoopDirection = 0;
    app.rightStickJumpDirection = 0;
    app.quitHolding = false;
    app.tunerHold.release();
    app.tunerResetHolding = false;
    app.tunerLeftTrigger = false;
    app.tunerRightTrigger = false;
    if (app.tunerOpen && app.testSignalUiActive) stopTestSignal(app);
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
    if (app.browserMode != BrowserMode::Files) return;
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
    app.settingsOpen = false;
    app.browserMode = BrowserMode::Files;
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

    if (key == SDLK_F2) {
        if (app.tunerOpen) closeTuner(app);
        else if (app.settingsOpen) closeSettings(app);
        else openSettings(app);
        return;
    }
    if (key == SDLK_F3) {
        if (app.tunerOpen) closeTuner(app);
        else openTuner(app);
        return;
    }
    if (app.tunerOpen) {
        if (key == SDLK_ESCAPE || key == SDLK_BACKSPACE) closeTuner(app);
        else if (key == SDLK_TAB)
            app.tunerSelectedBand = (app.tunerSelectedBand + 1) % 5;
        else if (key == SDLK_UP) startTunerHold(app, app.shiftDown ? 3 : 0, 1);
        else if (key == SDLK_DOWN) startTunerHold(app, app.shiftDown ? 3 : 0, -1);
        else if (key == SDLK_LEFT) startTunerHold(app, app.shiftDown ? 2 : 1, -1);
        else if (key == SDLK_RIGHT) startTunerHold(app, app.shiftDown ? 2 : 1, 1);
        else if (key == SDLK_RETURN) toggleTestSignal(app);
        else if (key == SDLK_x) cycleTestType(app);
        else if (key == SDLK_y) cycleTestChannel(app);
        else if (key == SDLK_PAGEUP) cycleEqPreset(app, 1);
        else if (key == SDLK_PAGEDOWN) cycleEqPreset(app, -1);
        else if (key == SDLK_s) {
            app.eqSettings.bypass = !app.eqSettings.bypass;
            applyEq(app);
        } else if (key == SDLK_EQUALS) adjustTestStick(app, true, 1);
        else if (key == SDLK_MINUS) adjustTestStick(app, true, -1);
        else if (key == SDLK_RIGHTBRACKET) adjustTestStick(app, false, 1);
        else if (key == SDLK_LEFTBRACKET) adjustTestStick(app, false, -1);
        return;
    }
    if (app.settingsOpen) {
        if (app.settingsPage == SettingsPage::KeyMap) {
            if (key == SDLK_ESCAPE || key == SDLK_BACKSPACE) {
                if (app.keyMapListening) {
                    app.keyMapListening = false;
                    app.keyMapMessage = "CANCELLED";
                } else app.settingsPage = SettingsPage::Main;
            } else if (app.keyMapListening) {
                // Capture is controller-only; ignore other keys.
            } else if (key == SDLK_UP) startDpadHold(app, true);
            else if (key == SDLK_DOWN) startDpadHold(app, false);
            else if (key == SDLK_LEFT || key == SDLK_PAGEUP)
                listStep(app, -kKeyMapVisibleRows);
            else if (key == SDLK_RIGHT || key == SDLK_PAGEDOWN)
                listStep(app, kKeyMapVisibleRows);
            else if (key == SDLK_y) resetKeyBinding(app);
            else if (key == SDLK_RETURN) {
                if (app.keyMapSelected == keyMapRowCount() - 1) {
                    app.keyMap = defaultKeyMap();
                    markKeyMapDirty(app);
                    app.keyMapMessage = "KEY MAP RESET TO DEFAULTS";
                } else {
                    app.keyMapListening = true;
                    app.keyMapListeningSinceMs = SDL_GetTicks();
                    app.keyMapMessage = "PRESS CONTROLLER BUTTON";
                }
            }
            return;
        }
        if (key == SDLK_ESCAPE || key == SDLK_BACKSPACE) {
            if (app.settingsPage != SettingsPage::Main)
                app.settingsPage = SettingsPage::Main;
            else closeSettings(app);
        } else if (key == SDLK_UP) startDpadHold(app, true);
        else if (key == SDLK_DOWN) startDpadHold(app, false);
        else if (key == SDLK_LEFT) settingsAdjust(app, -1);
        else if (key == SDLK_RIGHT) settingsAdjust(app, 1);
        else if (key == SDLK_RETURN) {
            if (app.settingsPage == SettingsPage::Main &&
                app.settingsSelected == kSettingsItemCount - 1) {
                app.quitHolding = true;
                app.quitHoldStartMs = SDL_GetTicks();
            } else if (app.settingsPage == SettingsPage::Main)
                settingsActivate(app);
        }
        return;
    }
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
        else if (key == SDLK_PAGEUP) listStep(app, -browserVisibleRows());
        else if (key == SDLK_PAGEDOWN) listStep(app, browserVisibleRows());
        else if (key == SDLK_p) {
            if (app.browserMode == BrowserMode::Files) openPlaylists(app);
            else {
                app.browserMode = BrowserMode::Files;
                refreshDirectory(app);
            }
        } else if (app.browserMode == BrowserMode::Files) {
            if (key == SDLK_RETURN || key == SDLK_l)
                browseLoadOrEnter(app, key == SDLK_l);
            else if (key == SDLK_BACKSPACE) browseParent(app);
            else if (key == SDLK_LEFT) browseGroup(app, -1);
            else if (key == SDLK_RIGHT) browseGroup(app, 1);
            else if (key == SDLK_x && !app.entries.empty()) {
                const auto& entry = app.entries[static_cast<std::size_t>(app.selected)];
                if (!entry.directory && !entry.playlist)
                    beginAddToPlaylist(app, app.directory / fs::u8path(entry.name));
            }
        } else if (app.browserMode == BrowserMode::Playlists) {
            if (key == SDLK_RETURN && !app.playlists.empty())
                openPlaylist(app, app.playlists[static_cast<std::size_t>(
                                      app.playlistSelected)]);
            else if (key == SDLK_x) createAndOpenPlaylist(app);
            else if (key == SDLK_BACKSPACE) {
                app.browserMode = BrowserMode::Files;
                refreshDirectory(app);
            }
        } else if (app.browserMode == BrowserMode::PlaylistTracks) {
            if (key == SDLK_RETURN) loadPlaylistTrack(app);
            else if (key == SDLK_x) removePlaylistTrack(app);
            else if (key == SDLK_y) app.playlistMoveMode = !app.playlistMoveMode;
            else if (key == SDLK_BACKSPACE) openPlaylists(app);
        } else if (app.browserMode == BrowserMode::AddToPlaylist) {
            if (key == SDLK_RETURN) confirmAddToPlaylist(app);
            else if (key == SDLK_BACKSPACE) app.browserMode = BrowserMode::Files;
        }
        return;
    }

    if (key == SDLK_HOME) returnToStart(app);
    else if (key == SDLK_SPACE) togglePlay(app);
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
    else if (key == SDLK_UP || key == SDLK_DOWN ||
             key == SDLK_LEFT || key == SDLK_RIGHT) {
        if (app.tunerOpen) app.tunerHold.release();
        else if (key == SDLK_UP) stopDpadHold(app, true);
        else if (key == SDLK_DOWN) stopDpadHold(app, false);
    }
    else if (key == SDLK_RETURN) app.quitHolding = false;
    app.shiftDown = (event.keysym.mod & KMOD_SHIFT) != 0;
}

void updateInputRepeat(AppState& app, uint32_t nowMs) {
    if (app.tunerOpen) {
        if (app.testSignalUiActive &&
            nowMs - app.testSignalStartedAtMs > 1000U &&
            !app.audio.testSignalActive()) {
            app.testSignal.enabled = false;
            app.testSignalUiActive = false;
            app.tunerMessage = "TEST SIGNAL AUTO STOPPED";
        }
        if (app.tunerResetHolding &&
            nowMs - app.tunerResetHoldStartMs >= 1000U) {
            app.tunerResetHolding = false;
            ensureUserEq(app);
            app.eqSettings.userBands[static_cast<std::size_t>(
                app.tunerSelectedBand)] =
                EqSettings{}.userBands[static_cast<std::size_t>(
                    app.tunerSelectedBand)];
            applyEq(app);
            app.tunerMessage = "BAND RESET";
        }
        if (app.tunerHold.active()) {
            app.tunerHold.poll(nowMs, true,
                [&](int direction, HoldRepeater::Stage stage) {
                    adjustEq(app, app.tunerHoldKind, direction,
                             stage == HoldRepeater::Slow ? 1 : 2);
                });
        }
    }
    if (app.keyMapListening &&
        nowMs - app.keyMapListeningSinceMs >= 10000U) {
        app.keyMapListening = false;
        app.keyMapL2Down = false;
        app.keyMapMessage = "CANCELLED";
    }
    if (app.settingsOpen && app.quitHolding &&
        nowMs - app.quitHoldStartMs >= 1000U) {
        app.quitHolding = false;
        app.browserHistoryDirty = true;
        app.browserHistoryDirtyAtMs = nowMs;
        app.running = false;
        return;
    }
    if (app.browsing && !app.settingsOpen) {
        app.browserPageHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage) {
            listStep(app, direction * browserVisibleRows());
        });
        if (app.browserMode == BrowserMode::Files) {
            app.browserTabHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage) {
                browseGroup(app, direction);
            });
        }
    }
    if (app.bpmClearHolding && nowMs - app.bpmClearHoldStartMs >= kClearBpmHoldMs) {
        app.bpmClearHolding = false;
        app.bpmModel.clear();
        syncBpm(app);
        app.status = "BPM CLEARED";
    }
    if (app.editHold.active()) {
        app.editHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage stage) {
            if (app.browsing || app.settingsOpen || !requireBpm(app)) return;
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
    const bool listScreen = app.browsing || app.settingsOpen;
    if (app.dpadHoldIsTempo == listScreen) {  // screen changed mid-hold
        app.dpadHold.release();
        return;
    }
    const bool fine = app.functionDown || app.shiftDown || app.dpadHoldFine;
    if (app.dpadHoldIsTempo) {
        app.dpadHold.poll(nowMs, !fine, [&](int direction, HoldRepeater::Stage stage) {
            const double step = fine ? kTempoFineStep
                : (stage == HoldRepeater::Slow ? kTempoStep
                                               : kTempoStep * kFastStepMultiplier);
            adjustTempoStep(app, direction, step, true);
        });
    } else {
        app.dpadHold.poll(nowMs, true, [&](int direction, HoldRepeater::Stage stage) {
            listStep(app, direction * browseRowsForStage(stage));
        });
    }
}

void dispatchDeckAction(AppState& app, InputAction action, InputButton mapped,
                        uint32_t timestampMs) {
    switch (action) {
        case InputAction::Settings: openSettings(app); break;
        case InputAction::Tuner: openTuner(app); break;
        case InputAction::Play: togglePlay(app); break;
        case InputAction::Cue: startCuePreview(app); break;
        case InputAction::Tap: tapTempo(app, timestampMs); break;
        case InputAction::Quantize: toggleQuantize(app); break;
        case InputAction::BeatClick:
            app.audio.setBeatClick(app.bpmModel.set, app.bpmModel.bpm,
                                   static_cast<double>(app.bpmModel.phase));
            app.status = "BEAT CLICK";
            break;
        case InputAction::ReturnToStart: returnToStart(app); break;
        case InputAction::WaveZoomIn: case InputAction::WaveZoomOut: {
            static constexpr int kZoomBeats[] = {8, 16, 32, 64};
            app.waveformZoomIndex = std::clamp(
                app.waveformZoomIndex +
                    (action == InputAction::WaveZoomIn ? -1 : 1), 0, 3);
            app.status = "WAVEFORM " +
                std::to_string(kZoomBeats[app.waveformZoomIndex]) + " BEATS";
            break;
        }
        case InputAction::TempoUp: case InputAction::FineUp:
            startDpadHold(app, true);
            app.dpadHoldFine = action == InputAction::FineUp;
            break;
        case InputAction::TempoDown: case InputAction::FineDown:
            startDpadHold(app, false);
            app.dpadHoldFine = action == InputAction::FineDown;
            break;
        case InputAction::JumpLeft: beatJump(app, -1); break;
        case InputAction::JumpRight: beatJump(app, 1); break;
        case InputAction::BendDown: pitchBend(app, -0.04f); break;
        case InputAction::BendUp: pitchBend(app, 0.04f); break;
        case InputAction::Page: app.hotCuePage = 1 - app.hotCuePage; break;
        case InputAction::Range: cycleTempoRange(app); break;
        case InputAction::Browse: resetInputState(app); openBrowser(app); break;
        case InputAction::Loop: cycleLoopController(app); break;
        case InputAction::LoopClear:
            app.loopIn = 0; app.loopOut = 0;
            app.loopStage = LoopStage::None;
            setLoop(app, 0, 0, false);
            markCuesDirty(app);
            app.status = "LOOP CLEARED";
            break;
        case InputAction::LoopDouble: adjustLoopLengthController(app, true); break;
        case InputAction::LoopHalf: adjustLoopLengthController(app, false); break;
        case InputAction::JumpLess: case InputAction::JumpMore:
            app.beatJumpIndex = std::clamp(
                app.beatJumpIndex + (action == InputAction::JumpMore ? 1 : -1),
                0, 5);
            app.status = "BEAT JUMP " +
                         std::to_string(1 << app.beatJumpIndex) + " BEATS";
            break;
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
                static_cast<int>(action) - static_cast<int>(InputAction::HotA),
                false);
            break;
        case InputAction::DeleteA: case InputAction::DeleteB:
        case InputAction::DeleteC: case InputAction::DeleteD:
            activateHotCue(app, app.hotCuePage * 4 +
                static_cast<int>(action) - static_cast<int>(InputAction::DeleteA),
                true);
            break;
        case InputAction::GridLeft: case InputAction::GridRight:
        case InputAction::BpmDown: case InputAction::BpmUp: {
            const bool bpm =
                action == InputAction::BpmDown || action == InputAction::BpmUp;
            const int direction = (action == InputAction::GridLeft ||
                                   action == InputAction::BpmDown) ? -1 : 1;
            if (requireBpm(app)) {
                if (bpm)
                    editBpm(app, app.bpmModel.nudge(direction * kBpmFineStep),
                            "BPM ADJUSTED");
                else
                    editBpm(app,
                            app.bpmModel.shiftPhaseMs(direction * kPhaseFineMs),
                            "GRID SHIFTED");
                app.editHoldButton = mapped;
                app.editHoldIsBpm = bpm;
                app.editHold.press(direction, timestampMs);
            }
            break;
        }
        default: break;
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
    if (app.tunerOpen) {
        if (!down) {
            if (button == SDL_CONTROLLER_BUTTON_DPAD_UP ||
                button == SDL_CONTROLLER_BUTTON_DPAD_DOWN ||
                button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ||
                button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
                app.tunerHold.release();
            if (button == kPrintedB) app.tunerResetHolding = false;
            return;
        }
        if (!known) return;
        if (app.functionDown && mapped == InputButton::B) {
            app.tunerResetHolding = true;
            app.tunerResetHoldStartMs = timestampMs ? timestampMs : SDL_GetTicks();
        } else if (mapped == InputButton::B) {
            closeTuner(app);
        } else if (mapped == InputButton::A) {
            toggleTestSignal(app);
        } else if (mapped == InputButton::X) {
            cycleTestType(app);
        } else if (mapped == InputButton::Y) {
            cycleTestChannel(app);
        } else if (mapped == InputButton::L1) {
            app.tunerSelectedBand = (app.tunerSelectedBand + 4) % 5;
        } else if (mapped == InputButton::R1) {
            app.tunerSelectedBand = (app.tunerSelectedBand + 1) % 5;
        } else if (mapped == InputButton::Select) {
            app.eqSettings.bypass = !app.eqSettings.bypass;
            app.tunerMessage = app.eqSettings.bypass ? "EQ BYPASS" : "EQ ACTIVE";
            applyEq(app);
        } else if (mapped == InputButton::Up) {
            startTunerHold(app, app.functionDown ? 3 : 0, 1);
        } else if (mapped == InputButton::Down) {
            startTunerHold(app, app.functionDown ? 3 : 0, -1);
        } else if (mapped == InputButton::Left) {
            startTunerHold(app, app.functionDown ? 2 : 1, -1);
        } else if (mapped == InputButton::Right) {
            startTunerHold(app, app.functionDown ? 2 : 1, 1);
        }
        return;
    }
    if (app.settingsOpen) {
        if (!down) {
            if (button == kPrintedA) app.quitHolding = false;
            if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) stopDpadHold(app, true);
            if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) stopDpadHold(app, false);
            return;
        }
        if (!known) return;
        if (app.settingsPage == SettingsPage::KeyMap) {
            if (app.keyMapListening) {
                if (app.functionDown && mapped == InputButton::Start) {
                    app.keyMapListening = false;
                    app.keyMapL2Down = false;
                    app.keyMapMessage = "CANCELLED";
                } else {
                    uint8_t modifiers =
                        app.functionDown ? FunctionModifier : NoModifier;
                    if (app.keyMapL2Down) {
                        modifiers |= L2Modifier;
                        app.keyMapL2Used = true;
                    }
                    captureKeyBinding(app, modifiers, mapped);
                }
            } else if (mapped == InputButton::Up ||
                       mapped == InputButton::Down) {
                startDpadHold(app, mapped == InputButton::Up);
            } else if (mapped == InputButton::Left ||
                       mapped == InputButton::L1) {
                listStep(app, -kKeyMapVisibleRows);
            } else if (mapped == InputButton::Right ||
                       mapped == InputButton::R1) {
                listStep(app, kKeyMapVisibleRows);
            } else if (mapped == InputButton::A) {
                if (app.keyMapSelected == keyMapRowCount() - 1) {
                    app.keyMap = defaultKeyMap();
                    markKeyMapDirty(app);
                    app.keyMapMessage = "KEY MAP RESET TO DEFAULTS";
                } else {
                    app.keyMapListening = true;
                    app.keyMapListeningSinceMs =
                        timestampMs ? timestampMs : SDL_GetTicks();
                    app.keyMapL2Down = false;
                    app.keyMapL2Used = false;
                    app.keyMapMessage = "PRESS BUTTON  (FN / L2 + BUTTON OK)";
                }
            } else if (mapped == InputButton::Y) {
                resetKeyBinding(app);
            } else if (mapped == InputButton::B ||
                       mapped == InputButton::Start) {
                app.settingsPage = SettingsPage::Main;
            }
            return;
        }
        if (app.functionDown && mapped == InputButton::Start) {
            closeSettings(app);
        } else if (mapped == InputButton::Up || mapped == InputButton::Down) {
            startDpadHold(app, mapped == InputButton::Up);
        } else if (mapped == InputButton::Left || mapped == InputButton::Right) {
            if (app.settingsPage == SettingsPage::Main)
                settingsAdjust(app, mapped == InputButton::Left ? -1 : 1);
        } else if (mapped == InputButton::A) {
            if (app.settingsPage == SettingsPage::Main &&
                app.settingsSelected == kSettingsItemCount - 1) {
                app.quitHolding = true;
                app.quitHoldStartMs = timestampMs ? timestampMs : SDL_GetTicks();
            } else if (app.settingsPage == SettingsPage::Main) {
                settingsActivate(app);
            }
        } else if (mapped == InputButton::B || mapped == InputButton::Start) {
            if (app.settingsPage != SettingsPage::Main)
                app.settingsPage = SettingsPage::Main;
            else closeSettings(app);
        }
        return;
    }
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
        if (app.functionDown && mapped == InputButton::Start) {
            openSettings(app);
        } else if (app.functionDown && mapped == InputButton::A) {
            openTuner(app);
        } else if (mapped == InputButton::Up || mapped == InputButton::Down) {
            startDpadHold(app, mapped == InputButton::Up);
        } else if (mapped == InputButton::Select) {
            if (app.browserMode == BrowserMode::Files) openPlaylists(app);
            else {
                app.browserMode = BrowserMode::Files;
                app.playlistMoveMode = false;
                refreshDirectory(app);
            }
        } else if (mapped == InputButton::Start) {
            resetInputState(app);
            app.browsing = false;
        } else if (mapped == InputButton::L1 || mapped == InputButton::R1) {
            const int direction = mapped == InputButton::L1 ? -1 : 1;
            listStep(app, direction * browserVisibleRows());
            app.browserPageHold.press(direction, timestampMs);
        } else if (app.browserMode == BrowserMode::Files) {
            if (mapped == InputButton::A) browseLoadOrEnter(app, true);
            else if (mapped == InputButton::B) browseParent(app);
            else if (mapped == InputButton::X && !app.entries.empty()) {
                const auto& entry = app.entries[static_cast<std::size_t>(app.selected)];
                if (!entry.directory && !entry.playlist)
                    beginAddToPlaylist(app, app.directory / fs::u8path(entry.name));
            }
        } else if (app.browserMode == BrowserMode::Playlists) {
            if (mapped == InputButton::A && !app.playlists.empty()) {
                openPlaylist(app, app.playlists[static_cast<std::size_t>(
                                      app.playlistSelected)]);
            } else if (mapped == InputButton::X) {
                createAndOpenPlaylist(app);
            } else if (mapped == InputButton::B) {
                app.browserMode = BrowserMode::Files;
                refreshDirectory(app);
            }
        } else if (app.browserMode == BrowserMode::PlaylistTracks) {
            if (mapped == InputButton::A) loadPlaylistTrack(app);
            else if (mapped == InputButton::X) removePlaylistTrack(app);
            else if (mapped == InputButton::Y) {
                app.playlistMoveMode = !app.playlistMoveMode;
                app.status = app.playlistMoveMode ? "MOVE TRACK" : "MOVE DONE";
            } else if (mapped == InputButton::B) {
                app.playlistMoveMode = false;
                openPlaylists(app);
            }
        } else if (app.browserMode == BrowserMode::AddToPlaylist) {
            if (mapped == InputButton::A) confirmAddToPlaylist(app);
            else if (mapped == InputButton::B) {
                app.pendingAddTrack.clear();
                app.browserMode = BrowserMode::Files;
            }
        }
        return;
    }
    if (!down) {
        if (known) {
            InputAction& active =
                app.activeDeckActions[static_cast<std::size_t>(mapped)];
            if (active == InputAction::BendDown ||
                active == InputAction::BendUp) pitchBend(app, 0.0f);
            const KeyBinding* cue = findActionBinding(app.keyMap,
                                                      InputAction::Cue);
            if (active == InputAction::Cue ||
                (active == InputAction::None && cue &&
                 cue->modifiers == 0 && cue->button == mapped))
                endCuePreview(app);
            if (active == InputAction::ClearBpm) cancelBpmClearHold(app);
            if (active == InputAction::BeatClick)
                app.audio.setBeatClick(false, 0.0, 0.0);
            if (active == InputAction::TempoUp ||
                active == InputAction::FineUp) stopDpadHold(app, true);
            if (active == InputAction::TempoDown ||
                active == InputAction::FineDown) stopDpadHold(app, false);
            if (app.editHoldButton == mapped) app.editHold.release();
            active = InputAction::None;
        }
        if (button == SDL_CONTROLLER_BUTTON_LEFTSTICK && app.browsing) {
            resetInputState(app);
            app.browsing = false;
        }
        if (button == SDL_CONTROLLER_BUTTON_START) app.startDown = false;
        if (button == SDL_CONTROLLER_BUTTON_BACK) app.selectDown = false;
        return;
    }
    if (button == SDL_CONTROLLER_BUTTON_START) app.startDown = true;
    if (button == SDL_CONTROLLER_BUTTON_BACK) app.selectDown = true;
    if (!known) return;

    uint8_t modifiers = app.functionDown ? FunctionModifier : NoModifier;
    if (app.leftTriggerDown) {
        modifiers |= L2Modifier;
        app.leftTriggerUsed = true;
    }
    const KeyBinding* binding = findKeyBinding(app.keyMap, modifiers, mapped);
    if (!binding && (modifiers & L2Modifier)) {
        binding = findKeyBinding(
            app.keyMap,
            static_cast<uint8_t>(modifiers & ~L2Modifier), mapped);
    }
    if (!binding) return;
    app.activeDeckActions[static_cast<std::size_t>(mapped)] = binding->action;
    dispatchDeckAction(app, binding->action, mapped, timestampMs);
}
void handleControllerAxis(AppState& app, const SDL_ControllerAxisEvent& event) {
    if (app.tunerOpen) {
        if (event.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ||
            event.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            const bool left = event.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT;
            bool& held = left ? app.tunerLeftTrigger : app.tunerRightTrigger;
            const bool pressed =
                static_cast<int>(event.value) >= kTriggerPressThreshold;
            if (pressed && !held) cycleEqPreset(app, left ? -1 : 1);
            held = pressed;
        } else if (event.axis == SDL_CONTROLLER_AXIS_RIGHTY) {
            if (event.value < -14000) adjustTestStick(app, true, 1);
            else if (event.value > 14000) adjustTestStick(app, true, -1);
        } else if (event.axis == SDL_CONTROLLER_AXIS_RIGHTX) {
            if (event.value < -14000) adjustTestStick(app, false, -1);
            else if (event.value > 14000) adjustTestStick(app, false, 1);
        }
        return;
    }
    if (app.settingsOpen) {
        if (app.settingsPage == SettingsPage::KeyMap && app.keyMapListening) {
            const uint8_t modifiers =
                (app.functionDown ? FunctionModifier : NoModifier) |
                (app.keyMapL2Down ? L2Modifier : NoModifier);
            if (event.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) {
                const bool pressed =
                    static_cast<int>(event.value) >= kTriggerPressThreshold;
                if (pressed && !app.keyMapL2Down) {
                    app.keyMapL2Down = true;
                    app.keyMapL2Used = false;
                } else if (!pressed && app.keyMapL2Down) {
                    const bool used = app.keyMapL2Used;
                    app.keyMapL2Down = false;
                    if (!used) {
                        captureKeyBinding(
                            app,
                            app.functionDown ? FunctionModifier : NoModifier,
                            InputButton::L2);
                    }
                }
            } else if (event.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
                if (static_cast<int>(event.value) >= kTriggerPressThreshold)
                    captureKeyBinding(app, modifiers, InputButton::R2);
            } else if (event.axis == SDL_CONTROLLER_AXIS_RIGHTY ||
                       event.axis == SDL_CONTROLLER_AXIS_RIGHTX) {
                const int value = static_cast<int>(event.value);
                if (value < -14000 || value > 14000) {
                    const InputButton mapped =
                        event.axis == SDL_CONTROLLER_AXIS_RIGHTY
                            ? (value < 0 ? InputButton::StickUp
                                         : InputButton::StickDown)
                            : (value < 0 ? InputButton::StickLeft
                                         : InputButton::StickRight);
                    captureKeyBinding(app, modifiers, mapped);
                }
            }
        }
        return;
    }
    if (app.browsing) {
        if (app.browserMode != BrowserMode::Files) return;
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
                app.leftTriggerUsed = false;
            } else if (!pressed && app.leftTriggerDown &&
                       !app.leftTriggerUsed) {
                const uint8_t modifiers =
                    app.functionDown ? FunctionModifier : NoModifier;
                const KeyBinding* binding =
                    findKeyBinding(app.keyMap, modifiers, InputButton::L2);
                if (binding && keyActionRemappable(binding->action))
                    dispatchDeckAction(app, binding->action, InputButton::L2,
                                       event.timestamp);
            }
            app.leftTriggerDown = pressed;
            // Momentary beat click: hold Function+L2. Never latches,
            // so it cannot leak into a club output unnoticed.
            app.audio.setBeatClick(
                pressed && app.functionDown && app.bpmModel.set,
                app.bpmModel.bpm,
                static_cast<double>(app.bpmModel.phase));
        } else if (pressed && !app.rightTriggerDown) {
            app.rightTriggerDown = true;
            app.rightTriggerUsed = app.leftTriggerDown;
            app.rightTriggerModifiers =
                app.functionDown ? FunctionModifier : NoModifier;
            app.rightTriggerDownAtMs = event.timestamp;
        } else if (!pressed && app.rightTriggerDown) {
            const bool tap = !app.rightTriggerUsed &&
                event.timestamp - app.rightTriggerDownAtMs <= kLoopTapMaxMs;
            app.rightTriggerDown = false;
            if (tap && !app.browsing) {
                const KeyBinding* binding = findKeyBinding(
                    app.keyMap, app.rightTriggerModifiers, InputButton::R2);
                if (!binding)
                    binding = findKeyBinding(app.keyMap, 0, InputButton::R2);
                if (binding)
                    dispatchDeckAction(app, binding->action, InputButton::R2,
                                       event.timestamp);
            }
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
            if (app.browsing) return;
            const InputButton mapped = event.axis == SDL_CONTROLLER_AXIS_RIGHTY
                ? (direction < 0 ? InputButton::StickUp : InputButton::StickDown)
                : (direction < 0 ? InputButton::StickLeft : InputButton::StickRight);
            uint8_t modifiers =
                app.functionDown ? FunctionModifier : NoModifier;
            if (app.leftTriggerDown) modifiers |= L2Modifier;
            const KeyBinding* binding =
                findKeyBinding(app.keyMap, modifiers, mapped);
            if (!binding && modifiers != 0)
                binding = findKeyBinding(app.keyMap, 0, mapped);
            if (!binding) return;
            dispatchDeckAction(app, binding->action, mapped, event.timestamp);
        }
        return;
    }
    if (app.rightTriggerDown && std::abs(static_cast<int>(event.value)) > 14000)
        app.rightTriggerUsed = true;
    if (app.browsing) return;
    if (event.axis == SDL_CONTROLLER_AXIS_LEFTX) {
        if (app.functionDown) {
            if (app.stickBend != 0.0f) {
                app.stickBend = 0.0f;
                updateRate(app);
            }
            // Function + left stick: coarse seek (previous behaviour).
            if (std::abs(static_cast<int>(event.value)) > 14000 &&
                app.audio.frames()) {
                const int64_t delta = static_cast<int64_t>(event.value) * 5;
                const int64_t next = std::clamp(
                    static_cast<int64_t>(currentPosition(app)) + delta,
                    int64_t{0},
                    static_cast<int64_t>(app.audio.frames() - 1));
                setPosition(app, static_cast<uint64_t>(next),
                            app.audio.playing());
            }
            return;
        }
        // Analog pitch bend for beatmatching: deflection-proportional,
        // max +/-8%, soft curve for fine control near centre.
        constexpr double kDeadZone = 6000.0;
        const double value = static_cast<double>(event.value);
        double amount = 0.0;
        if (std::abs(value) > kDeadZone) {
            const double norm =
                (std::abs(value) - kDeadZone) / (32767.0 - kDeadZone);
            amount = std::copysign(std::pow(norm, 1.5) * 0.08, value);
        }
        if (std::abs(amount - app.stickBend) > 0.00005) {
            app.stickBend = static_cast<float>(amount);
            updateRate(app);
        }
        return;
    }
    if (event.axis == SDL_CONTROLLER_AXIS_LEFTY && !app.functionDown) {
        // Tempo fader: down = faster (CDJ style). Releasing the stick
        // keeps the tempo; pickup prevents a jump on the next touch.
        constexpr double kDeadZone = 4000.0;
        const double value = static_cast<double>(event.value);
        if (std::abs(value) <= kDeadZone) {
            app.stickFaderPickedUp = false;
            app.stickFaderLastTarget = 0.0;
            return;
        }
        const double range = std::min(tempoRange(app), 50.0);
        double target = value / 32767.0 * range;
        if (std::abs(target) < 0.15) target = 0.0;
        if (!app.stickFaderPickedUp) {
            const bool crossed =
                (app.stickFaderLastTarget - app.tempoPercent) *
                    (target - app.tempoPercent) <= 0.0 &&
                app.stickFaderLastTarget != 0.0;
            if (std::abs(target - app.tempoPercent) < 0.3 || crossed)
                app.stickFaderPickedUp = true;
            app.stickFaderLastTarget = target;
            if (!app.stickFaderPickedUp) return;
        }
        app.stickFaderLastTarget = target;
        if (std::abs(target - app.tempoPercent) > 0.005) {
            if (app.bpmModel.tap.active() &&
        std::abs(target - app.tempoPercent) > 0.1) {
        app.bpmModel.tap.reset();
        app.status = "TAP RESET: TEMPO CHANGED";
    }
    app.tempoPercent = target;
            updateRate(app);
        }
    }
}

} // namespace brickdjp
