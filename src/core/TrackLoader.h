#pragma once

#include "core/AppState.h"

#include <filesystem>

namespace brickdjp {

bool loadTrack(AppState& app, const std::filesystem::path& path);
void updateTrackLoader(AppState& app);
void updateWarmTargets(AppState& app);

} // namespace brickdjp
