#pragma once

#include "core/input/InputTypes.h"

#include <SDL_gamecontroller.h>

#include <cstdint>
#include <vector>

namespace djplayer::platform {

// SDL2 input adapter for the host simulator. The UI thread pumps SDL events
// (required by SDL on Windows) and forwards raw InputEvents to the Input
// thread. The target build will use the evdev adapter for transport controls
// (ARC-009), but the logical mapping is identical.
class SdlInputBackend {
public:
    SdlInputBackend() = default;
    ~SdlInputBackend();

    SdlInputBackend(const SdlInputBackend&) = delete;
    SdlInputBackend& operator=(const SdlInputBackend&) = delete;

    bool open();
    void close();

    // Drains pending SDL events and appends translated raw input events.
    void poll(std::int64_t now_us, std::vector<input::InputEvent>& out);

    [[nodiscard]] bool quitRequested() const noexcept { return quit_; }
    [[nodiscard]] const char* controllerName() const noexcept {
        return controller_name_;
    }

private:
    void openController(int device_index);
    void closeController();
    void handleAxis(std::uint8_t axis,
                    std::int16_t value,
                    std::int64_t timestamp_us,
                    std::vector<input::InputEvent>& out);
    void handleTrigger(bool left,
                       std::int16_t value,
                       std::int64_t timestamp_us,
                       std::vector<input::InputEvent>& out);

    SDL_GameController* controller_{nullptr};
    int controller_id_{-1};
    bool left_trigger_down_{false};
    bool right_trigger_down_{false};
    bool right_stick_left_{false};
    bool right_stick_right_{false};
    bool left_stick_up_{false};
    bool left_stick_down_{false};
    bool quit_{false};
    const char* controller_name_{"none"};
};

}  // namespace djplayer::platform
