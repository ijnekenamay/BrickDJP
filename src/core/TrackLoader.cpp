#include "core/TrackLoader.h"

#include "core/BpmStore.h"
#include "core/CueStore.h"
#include "decode/AudioDecoder.h"
#include "input/Input.h"

#include <system_error>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <utility>

namespace brickdjp {
namespace {

std::string fileTitle(const std::filesystem::path& path) {
    const std::string title = path.stem().u8string();
    return title.empty() ? "UNTITLED TRACK" : title;
}

bool isAudioFile(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".wav" || extension == ".mp3" || extension == ".flac" ||
           extension == ".m4a" || extension == ".aac" ||
           extension == ".aif" || extension == ".aiff";
}

} // namespace

void reportLoadFailure(AppState& app, const std::string& reason,
                       const std::filesystem::path& path) {
    app.loadFailure = reason;
    app.loadFailureUntilMs = SDL_GetTicks() + kLoadFailureMs;
    if (app.loadFailureUntilMs == 0) app.loadFailureUntilMs = 1;
    app.status = "LOAD FAILED - CURRENT TRACK CONTINUES";
    SDL_Log("LOAD: rejected reason=\"%s\" file=%s", reason.c_str(), path.u8string().c_str());
}

void flushBpm(AppState& app) {
    if (!app.bpmModel.dirty || app.bpmCacheDirectory.empty() || app.trackPath.empty()) return;
    const auto file = bpmCachePath(app.bpmCacheDirectory, app.trackPath);
    std::string error;
    if (app.bpmModel.set) {
        BpmRecord record;
        record.saved = true;
        record.bpm = app.bpmModel.bpm;
        record.phaseFrames = app.bpmModel.phase;
        if (!writeBpmRecord(file, record, error)) {
            app.error = error;
            return;
        }
    } else {
        std::error_code ec;
        std::filesystem::remove(file, ec);
    }
    app.bpmModel.dirty = false;
}

void flushCues(AppState& app) {
    if (!app.cuesDirty || app.trackPath.empty()) return;
    CueRecord record;
    record.saved = true;
    record.hotCues = app.hotCues;
    record.loopIn = app.loopIn;
    record.loopOut = app.loopOut;
    record.loopStage = app.loopStage;
    auto pending = std::find_if(app.pendingCueSaves.begin(), app.pendingCueSaves.end(),
        [&app](const PendingCueSave& save) { return save.track == app.trackPath; });
    if (pending == app.pendingCueSaves.end()) {
        const auto cache = app.cueCacheDirectory.empty()
            ? std::filesystem::path()
            : cueCachePath(app.cueCacheDirectory, app.trackPath);
        app.pendingCueSaves.push_back({app.trackPath, cache, record});
    } else {
        pending->record = record;
    }
    app.cuesDirty = false;
    retryCueSaves(app, SDL_GetTicks());
}

void retryCueSaves(AppState& app, uint32_t nowMs, bool force) {
    if (app.pendingCueSaves.empty()) {
        app.cueSaveFailed = false;
        app.cueRetryScheduled = false;
        return;
    }
    if (!force && app.cueRetryScheduled &&
        static_cast<int32_t>(nowMs - app.cueRetryAtMs) < 0) return;
    for (auto it = app.pendingCueSaves.begin(); it != app.pendingCueSaves.end();) {
        std::string error;
        if (it->cacheFile.empty() && !app.cueCacheDirectory.empty())
            it->cacheFile = cueCachePath(app.cueCacheDirectory, it->track);
        const bool saved = !it->cacheFile.empty() &&
            writeCueRecord(it->cacheFile, it->record, error);
        if (saved) {
            it = app.pendingCueSaves.erase(it);
        } else {
            SDL_Log("SAVE FAILED: cue file=%s reason=%s", it->track.u8string().c_str(),
                    error.empty() ? "CUE CACHE DIRECTORY UNAVAILABLE" : error.c_str());
            ++it;
        }
    }
    app.cueSaveFailed = !app.pendingCueSaves.empty();
    app.cueRetryScheduled = app.cueSaveFailed;
    app.cueRetryAtMs = nowMs + 5000U;
}

void migrateLegacySessionCues(AppState& app, const SessionState& state) {
    if (state.sourceVersion != 1 || state.trackPath != app.trackPath ||
        app.cueCacheDirectory.empty()) return;
    std::error_code ec;
    const bool exists = std::filesystem::exists(
        cueCachePath(app.cueCacheDirectory, app.trackPath), ec);
    if (ec) {
        SDL_Log("CUE CACHE CHECK FAILED: %s", ec.message().c_str());
    }
    if (exists || std::any_of(app.pendingCueSaves.begin(), app.pendingCueSaves.end(),
        [&app](const PendingCueSave& save) { return save.track == app.trackPath; })) return;
    const uint64_t frames = app.audio.frames();
    if (!frames || state.loopIn >= frames || state.loopOut > frames) return;
    for (const int64_t cue : state.hotCues) {
        if (cue < -1 || (cue >= 0 && static_cast<uint64_t>(cue) >= frames)) return;
    }
    app.hotCues = state.hotCues;
    app.loopIn = state.loopIn;
    app.loopOut = state.loopOut;
    app.loopStage = state.loopOut > state.loopIn
        ? (state.loopEnabled ? LoopStage::Active : LoopStage::Exited)
        : (state.loopIn > 0 ? LoopStage::InSet : LoopStage::None);
    updateWarmTargets(app);
    if (!app.audio.setLoop(app.loopIn, app.loopOut, state.loopEnabled)) {
        app.error = "SESSION LOOP RESTORE FAILED";
        SDL_Log("%s", app.error.c_str());
    }
    app.cuesDirty = true;
    flushCues(app);
}

bool loadTrack(AppState& app, const std::filesystem::path& path) {
    if (!isAudioFile(path)) {
        reportLoadFailure(app, "UNSUPPORTED FORMAT", path);
        return false;
    }
    uint64_t requestId = 0;
    if (!app.decoder.load(path, requestId)) {
        reportLoadFailure(app, "DECODE THREAD IS NOT RUNNING", path);
        return false;
    }

    resetInputState(app);
    app.pendingLoadRequestId = requestId;
    app.pendingTrackPath = path;
    app.error.clear();
    app.status = std::string("LOADING ") + audioFormatName(path);
    return true;
}

void updateWarmTargets(AppState& app) {
    std::array<uint64_t, kWarmTargetCount> targets;
    targets.fill(UINT64_MAX);
    if (!app.trackName.empty()) targets[0] = app.cuePosition;
    for (std::size_t i = 0; i < app.hotCues.size(); ++i) {
        if (app.hotCues[i] >= 0) {
            targets[i + 1] = static_cast<uint64_t>(app.hotCues[i]);
        }
    }
    if (app.loopOut > app.loopIn) {
        targets[9] = app.loopIn;
        targets[10] = app.loopOut;
    }
    app.decoder.setWarmTargets(targets);
}

void updateTrackLoader(AppState& app) {
    app.detailAnalyzer.poll(app.detailWaveform);
    if (!app.audioPriorityReported && app.audio.audioThreadPriorityAttempted()) {
        app.audioPriorityReported = true;
        if (app.audio.audioThreadPriorityEnabled()) {
            SDL_Log("AUDIO THREAD SCHED_FIFO ENABLED");
        } else {
            SDL_Log("AUDIO THREAD USING NORMAL PRIORITY");
        }
    }
    if (!app.bufferIncreaseHandled && app.audio.underrunCount() > 0) {
        app.bufferIncreaseHandled = true;
        std::string resizeError;
        if (!app.audio.adaptBufferAfterUnderrun(resizeError)) {
            app.error = std::move(resizeError);
            if (app.pendingLoadRequestId == 0) app.status = "AUDIO BUFFER ERROR";
        }
    }

    // While a load is pending the old track stays on screen; the new waveform is
    // taken only when the load commits.
    const auto takeWaveformIfIdle = [&app]() {
        if (app.pendingLoadRequestId == 0) app.decoder.takeWaveform(app.waveform);
    };
    TrackLoadResult result;
    if (!app.decoder.takeResult(result)) {
        takeWaveformIfIdle();
        return;
    }
    if (result.requestId == 0) {
        if (result.generation == app.audio.generation() && !result.error.empty()) {
            app.error = std::move(result.error);
            if (app.pendingLoadRequestId == 0) app.status = "PLAYBACK ERROR";
        }
        takeWaveformIfIdle();
        return;
    }
    if (result.requestId != app.pendingLoadRequestId ||
        app.pendingLoadRequestId == 0) {
        takeWaveformIfIdle();
        return;
    }

    if (!result.error.empty()) {
        const std::filesystem::path failed = app.pendingTrackPath;
        app.pendingTrackPath.clear();
        app.pendingLoadRequestId = 0;
        reportLoadFailure(app, result.error, failed);
        return;
    }

    flushBpm(app);
    flushCues(app);
    app.trackPath = app.pendingTrackPath;
    app.trackName = fileTitle(app.trackPath);
    app.directory = app.trackPath.parent_path();
    app.bpmModel.unset();
    if (!app.bpmCacheDirectory.empty()) {
        BpmRecord stored;
        if (readBpmRecord(bpmCachePath(app.bpmCacheDirectory, app.trackPath), stored)) {
            app.bpmModel.load(stored.bpm, stored.phaseFrames);
            app.bpmModel.wrap();
        }
    }
    app.bpm = app.bpmModel.set ? app.bpmModel.bpm : 0.0;
    app.originalBpm = app.bpm;
    app.tempoPercent = 0.0;
    app.bend = 0.0f;
    app.cuePosition = 0;
    app.loopIn = 0;
    app.loopOut = 0;
    app.loopStage = LoopStage::None;
    app.hotCues.fill(-1);
    if (!app.cueCacheDirectory.empty()) {
        CueRecord stored;
        const auto pending = std::find_if(app.pendingCueSaves.begin(), app.pendingCueSaves.end(),
            [&app](const PendingCueSave& save) { return save.track == app.trackPath; });
        const bool found = pending != app.pendingCueSaves.end()
            ? (stored = pending->record, true)
            : readCueRecord(cueCachePath(app.cueCacheDirectory, app.trackPath), stored);
        if (found) {
            app.hotCues = stored.hotCues;
            app.loopIn = stored.loopIn;
            app.loopOut = stored.loopOut;
            app.loopStage = stored.loopStage;
            if (result.frames > 0) {
                for (int64_t& cue : app.hotCues) {
                    if (cue >= 0 && static_cast<uint64_t>(cue) >= result.frames) cue = -1;
                }
                if (app.loopIn >= result.frames) {
                    app.loopIn = 0;
                    app.loopOut = 0;
                    app.loopStage = LoopStage::None;
                }
                app.loopOut = std::min<uint64_t>(app.loopOut, result.frames);
                if ((app.loopStage == LoopStage::Active ||
                     app.loopStage == LoopStage::Exited) &&
                    app.loopOut <= app.loopIn) {
                    app.loopOut = 0;
                    app.loopStage = LoopStage::InSet;
                }
            }
        }
    }
    app.cuesDirty = false;
    app.waveform.clear();
    app.detailAnalyzer.request(app.trackPath);
    app.error.clear();
    app.status = result.format + "  /  " + std::to_string(result.sourceRate) +
                 " HZ TO 48 KHZ";
    app.pendingTrackPath.clear();
    app.pendingLoadRequestId = 0;
    updateWarmTargets(app);
    const bool loopActive = app.loopStage == LoopStage::Active &&
                            app.loopOut > app.loopIn;
    app.audio.setLoop(app.loopIn, app.loopOut, loopActive);
    app.decoder.takeWaveform(app.waveform);
}

} // namespace brickdjp
