#pragma once

#include "core/AppState.h"

#include <SDL.h>

namespace brickdjp {

void refreshDirectory(AppState& app);
void pollBrowser(AppState& app);
void openBrowser(AppState& app);
void saveBrowserState(AppState& app);
void resetInputState(AppState& app);
void handleKeyDown(AppState& app, const SDL_KeyboardEvent& event);
void handleKeyUp(AppState& app, const SDL_KeyboardEvent& event);
void handleControllerButton(AppState& app, SDL_GameControllerButton button, bool down,
                            uint32_t timestampMs = 0);
void handleControllerAxis(AppState& app, const SDL_ControllerAxisEvent& event);
void updateInputRepeat(AppState& app, uint32_t nowMs);

} // namespace brickdjp
