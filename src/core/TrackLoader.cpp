#include "core/TrackLoader.h"

#include "core/BpmStore.h"
#include "decode/AudioDecoder.h"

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
           extension == ".m4a" || extension == ".aac";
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
    app.hotCues.fill(-1);
    app.waveform.clear();
    app.detailAnalyzer.request(app.trackPath);
    app.error.clear();
    app.status = result.format + "  /  " + std::to_string(result.sourceRate) +
                 " HZ TO 48 KHZ";
    app.pendingTrackPath.clear();
    app.pendingLoadRequestId = 0;
    updateWarmTargets(app);
    app.decoder.takeWaveform(app.waveform);
}

} // namespace brickdjp
