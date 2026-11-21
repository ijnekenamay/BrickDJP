#include "platform/sdl/SdlInputBackend.h"

#include <SDL.h>

#include <algorithm>
#include <cstdint>

namespace djplayer::platform {
namespace {

using input::InputEvent;
using input::InputEventType;
using input::PhysicalControl;

PhysicalControl mapKey(SDL_Keycode key) noexcept {
    switch (key) {
        case SDLK_z:
            return PhysicalControl::ButtonA;
        case SDLK_x:
            return PhysicalControl::ButtonB;
        case SDLK_c:
            return PhysicalControl::ButtonX;
        case SDLK_v:
            return PhysicalControl::ButtonY;
        case SDLK_UP:
            return PhysicalControl::DpadUp;
        case SDLK_DOWN:
            return PhysicalControl::DpadDown;
        case SDLK_LEFT:
            return PhysicalControl::DpadLeft;
        case SDLK_RIGHT:
            return PhysicalControl::DpadRight;
        case SDLK_q:
            return PhysicalControl::L1;
        case SDLK_e:
            return PhysicalControl::R1;
        case SDLK_1:
            return PhysicalControl::L2;
        case SDLK_3:
            return PhysicalControl::R2;
        case SDLK_f:
            return PhysicalControl::L3;
        case SDLK_g:
            return PhysicalControl::R3;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            return PhysicalControl::Start;
        case SDLK_BACKSPACE:
            return PhysicalControl::Select;
        case SDLK_TAB:
            return PhysicalControl::Menu;
        default:
            return PhysicalControl::None;
    }
}

PhysicalControl mapButton(std::uint8_t button) noexcept {
    switch (button) {
        case SDL_CONTROLLER_BUTTON_A:
            return PhysicalControl::ButtonA;
        case SDL_CONTROLLER_BUTTON_B:
            return PhysicalControl::ButtonB;
        case SDL_CONTROLLER_BUTTON_X:
            return PhysicalControl::ButtonX;
        case SDL_CONTROLLER_BUTTON_Y:
            return PhysicalControl::ButtonY;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            return PhysicalControl::DpadUp;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            return PhysicalControl::DpadDown;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            return PhysicalControl::DpadLeft;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            return PhysicalControl::DpadRight;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            return PhysicalControl::L1;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            return PhysicalControl::R1;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK:
            return PhysicalControl::L3;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
            return PhysicalControl::R3;
        case SDL_CONTROLLER_BUTTON_START:
            return PhysicalControl::Start;
        case SDL_CONTROLLER_BUTTON_BACK:
            return PhysicalControl::Select;
        case SDL_CONTROLLER_BUTTON_GUIDE:
            return PhysicalControl::Menu;
        default:
            return PhysicalControl::None;
    }
}

std::int64_t eventTimestamp(const SDL_Event& event,
                            std::int64_t now_us) noexcept {
    if (event.common.timestamp == 0) {
        return now_us;
    }
    return static_cast<std::int64_t>(event.common.timestamp) * 1'000;
}

void pushButton(std::int64_t timestamp_us,
                PhysicalControl control,
                bool down,
                std::vector<InputEvent>& out) {
    out.push_back(InputEvent{timestamp_us,
                             control,
                             down ? InputEventType::ButtonDown
                                  : InputEventType::ButtonUp,
                             down ? 1.0F : 0.0F});
}

void pushAxis(std::int64_t timestamp_us,
              PhysicalControl control,
              float value,
              std::vector<InputEvent>& out) {
    out.push_back(
        InputEvent{timestamp_us, control, InputEventType::AxisMotion, value});
}

}  // namespace

SdlInputBackend::~SdlInputBackend() { close(); }

bool SdlInputBackend::open() {
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        return false;
    }

    for (int index = 0; index < SDL_NumJoysticks(); ++index) {
        if (SDL_IsGameController(index)) {
            openController(index);
            break;
        }
    }
    return true;
}

void SdlInputBackend::close() {
    closeController();
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
}

void SdlInputBackend::openController(int device_index) {
    if (controller_ != nullptr) {
        return;
    }
    if (!SDL_IsGameController(device_index)) {
        return;
    }
    controller_ = SDL_GameControllerOpen(device_index);
    if (controller_ == nullptr) {
        return;
    }
    controller_id_ = SDL_JoystickInstanceID(
        SDL_GameControllerGetJoystick(controller_));
    const char* name = SDL_GameControllerName(controller_);
    controller_name_ = name != nullptr ? name : "unknown";
    SDL_GameControllerEventState(SDL_ENABLE);
}

void SdlInputBackend::closeController() {
    if (controller_ == nullptr) {
        return;
    }
    SDL_GameControllerClose(controller_);
    controller_ = nullptr;
    controller_id_ = -1;
    controller_name_ = "none";
    left_trigger_down_ = false;
    right_trigger_down_ = false;
}

void SdlInputBackend::handleTrigger(bool left,
                                    std::int16_t value,
                                    std::int64_t timestamp_us,
                                    std::vector<InputEvent>& out) {
    constexpr std::int16_t kThreshold = 16'384;
    bool& down = left ? left_trigger_down_ : right_trigger_down_;
    const bool pressed = value >= kThreshold;
    if (pressed == down) {
        return;
    }
    down = pressed;
    pushButton(timestamp_us,
               left ? PhysicalControl::L2 : PhysicalControl::R2,
               pressed,
               out);
}

void SdlInputBackend::handleAxis(std::uint8_t axis,
                                 std::int16_t value,
                                 std::int64_t timestamp_us,
                                 std::vector<InputEvent>& out) {
    if (axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) {
        handleTrigger(true, value, timestamp_us, out);
        return;
    }
    if (axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
        handleTrigger(false, value, timestamp_us, out);
        return;
    }

    const float normalized =
        std::clamp(static_cast<float>(value) / 32'767.0F, -1.0F, 1.0F);
    if (axis == SDL_CONTROLLER_AXIS_RIGHTX) {
        pushAxis(timestamp_us, PhysicalControl::RightStickX, normalized, out);
    } else if (axis == SDL_CONTROLLER_AXIS_LEFTY) {
        pushAxis(timestamp_us, PhysicalControl::LeftStickY, -normalized, out);
    }
}

void SdlInputBackend::poll(std::int64_t now_us,
                           std::vector<InputEvent>& out) {
    SDL_Event event{};
    while (SDL_PollEvent(&event) != 0) {
        const std::int64_t timestamp_us = eventTimestamp(event, now_us);
        switch (event.type) {
            case SDL_QUIT:
                quit_ = true;
                break;
            case SDL_KEYDOWN: {
                if (event.key.repeat != 0) {
                    break;
                }
                if (event.key.keysym.sym == SDLK_ESCAPE) {
                    quit_ = true;
                    break;
                }
                if (event.key.keysym.sym == SDLK_COMMA ||
                    event.key.keysym.sym == SDLK_PERIOD) {
                    if (event.key.keysym.sym == SDLK_COMMA) {
                        right_stick_left_ = true;
                    } else {
                        right_stick_right_ = true;
                    }
                    const float value = (right_stick_right_ ? 1.0F : 0.0F) -
                                        (right_stick_left_ ? 1.0F : 0.0F);
                    pushAxis(timestamp_us, PhysicalControl::RightStickX, value,
                             out);
                    break;
                }
                if (event.key.keysym.sym == SDLK_SEMICOLON ||
                    event.key.keysym.sym == SDLK_QUOTE) {
                    if (event.key.keysym.sym == SDLK_QUOTE) {
                        left_stick_up_ = true;
                    } else {
                        left_stick_down_ = true;
                    }
                    const float value = (left_stick_up_ ? 1.0F : 0.0F) -
                                        (left_stick_down_ ? 1.0F : 0.0F);
                    pushAxis(timestamp_us, PhysicalControl::LeftStickY, value,
                             out);
                    break;
                }
                pushButton(timestamp_us, mapKey(event.key.keysym.sym), true,
                           out);
                break;
            }
            case SDL_KEYUP: {
                if (event.key.keysym.sym == SDLK_COMMA ||
                    event.key.keysym.sym == SDLK_PERIOD) {
                    if (event.key.keysym.sym == SDLK_COMMA) {
                        right_stick_left_ = false;
                    } else {
                        right_stick_right_ = false;
                    }
                    const float value = (right_stick_right_ ? 1.0F : 0.0F) -
                                        (right_stick_left_ ? 1.0F : 0.0F);
                    pushAxis(timestamp_us, PhysicalControl::RightStickX, value,
                             out);
                    break;
                }
                if (event.key.keysym.sym == SDLK_SEMICOLON ||
                    event.key.keysym.sym == SDLK_QUOTE) {
                    if (event.key.keysym.sym == SDLK_QUOTE) {
                        left_stick_up_ = false;
                    } else {
                        left_stick_down_ = false;
                    }
                    const float value = (left_stick_up_ ? 1.0F : 0.0F) -
                                        (left_stick_down_ ? 1.0F : 0.0F);
                    pushAxis(timestamp_us, PhysicalControl::LeftStickY, value,
                             out);
                    break;
                }
                pushButton(timestamp_us, mapKey(event.key.keysym.sym), false,
                           out);
                break;
            }
            case SDL_CONTROLLERBUTTONDOWN:
                pushButton(timestamp_us, mapButton(event.cbutton.button), true,
                           out);
                break;
            case SDL_CONTROLLERBUTTONUP:
                pushButton(timestamp_us, mapButton(event.cbutton.button), false,
                           out);
                break;
            case SDL_CONTROLLERAXISMOTION:
                handleAxis(event.caxis.axis, event.caxis.value, timestamp_us,
                           out);
                break;
            case SDL_CONTROLLERDEVICEADDED:
                openController(event.cdevice.which);
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (controller_ != nullptr &&
                    event.cdevice.which == controller_id_) {
                    closeController();
                }
                break;
            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                    out.push_back(InputEvent{timestamp_us,
                                             PhysicalControl::None,
                                             InputEventType::Reset,
                                             0.0F});
                }
                break;
            default:
                break;
        }
    }
}

}  // namespace djplayer::platform
