#pragma once

#include "core/AppState.h"

#include <string>

namespace brickdjp {

constexpr int kWidth = 1024;
constexpr int kHeight = 768;

bool initializeUi(AppState& app, std::string& error);
void shutdownUi(AppState& app);
void renderFrame(AppState& app, bool present = true);

} // namespace brickdjp
