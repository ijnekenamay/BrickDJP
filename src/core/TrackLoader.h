#pragma once

#include "core/AppState.h"

#include <filesystem>

namespace brickdjp {

bool loadTrack(AppState& app, const std::filesystem::path& path);
void updateTrackLoader(AppState& app);
void updateWarmTargets(AppState& app);
// Writes the BPM/grid of the current track if it changed (tmp -> rename).
void flushBpm(AppState& app);

} // namespace brickdjp
