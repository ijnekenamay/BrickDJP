#pragma once

#include "core/AppState.h"
#include "core/SessionPersistence.h"

#include <filesystem>

namespace brickdjp {

constexpr uint32_t kLoadFailureMs = 3000;
// Records a rejected load: reason code shown for 3 s, old track left untouched.
void reportLoadFailure(AppState& app, const std::string& reason,
                       const std::filesystem::path& path);
bool loadTrack(AppState& app, const std::filesystem::path& path);
void updateTrackLoader(AppState& app);
void updateWarmTargets(AppState& app);
// Writes the BPM/grid of the current track if it changed (tmp -> rename).
void flushBpm(AppState& app);
// Writes Hot Cues and the loop range of the current track if they changed.
void flushCues(AppState& app);
void retryCueSaves(AppState& app, uint32_t nowMs, bool force = false);
void migrateLegacySessionCues(AppState& app, const SessionState& state);

} // namespace brickdjp
