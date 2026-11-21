#include "platform/evdev/EvdevInput.h"

#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <dirent.h>
#include <cstring>
#include <poll.h>

#include <algorithm>

namespace djplayer::platform {

EvdevInput::~EvdevInput() {
    shutdown();
}

bool EvdevInput::initialize(const std::string& device_path) {
    error_.clear();

    if (!device_path.empty()) {
        // Use specific device
        if (!openDevice(device_path)) {
            return false;
        }
    } else {
        // Auto-detect gamepad device
        DIR* dir = opendir("/dev/input");
        if (!dir) {
            error_ = "Failed to open /dev/input";
            return false;
        }

        struct dirent* entry;
        bool found = false;
        while ((entry = readdir(dir)) != nullptr) {
            if (strncmp(entry->d_name, "event", 5) == 0) {
                std::string path = "/dev/input/" + std::string(entry->d_name);
                if (openDevice(path)) {
                    // Check if it's a gamepad
                    char name[256] = {0};
                    ioctl(fd_, EVIOCGNAME(sizeof(name)), name);
                    std::string dev_name(name);
                    // Look for gamepad/joystick keywords
                    if (dev_name.find("gamepad") != std::string::npos ||
                        dev_name.find("joystick") != std::string::npos ||
                        dev_name.find("controller") != std::string::npos ||
                        dev_name.find("Gamepad") != std::string::npos) {
                        found = true;
                        break;
                    }
                    closeDevice();
                }
            }
        }
        closedir(dir);

        if (!found) {
            error_ = "No suitable gamepad device found";
            return false;
        }
    }

    // Start polling thread
    running_.store(true);
    poll_thread_ = std::thread(&EvdevInput::runPollThread, this);
    initialized_.store(true);
    return true;
}

void EvdevInput::shutdown() noexcept {
    running_.store(false);
    if (poll_thread_.joinable()) {
        poll_thread_.join();
    }
    closeDevice();
    initialized_.store(false);
}

bool EvdevInput::openDevice(const std::string& path) {
    fd_ = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd_ < 0) {
        return false;
    }

    // Check capabilities
    uint8_t ev_bit[EV_MAX / 8 + 1] = {0};
    if (ioctl(fd_, EVIOCGBIT(0, sizeof(ev_bit)), ev_bit) < 0) {
        close(fd_);
        fd_ = -1;
        return false;
    }

    // Must have EV_KEY and EV_ABS
    if (!(ev_bit[EV_KEY / 8] & (1 << (EV_KEY % 8))) ||
        !(ev_bit[EV_ABS / 8] & (1 << (EV_ABS % 8)))) {
        close(fd_);
        fd_ = -1;
        return false;
    }

    device_path_ = path;
    return true;
}

void EvdevInput::closeDevice() noexcept {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    device_path_.clear();
}

void EvdevInput::runPollThread() noexcept {
    struct pollfd pfd = {fd_, POLLIN, 0};
    struct input_event ev[64];

    while (running_.load()) {
        int ret = poll(&pfd, 1, 10);  // 10ms timeout
        if (ret <= 0) continue;

        ssize_t bytes = read(fd_, ev, sizeof(ev));
        if (bytes <= 0) continue;

        size_t count = bytes / sizeof(struct input_event);
        for (size_t i = 0; i < count; ++i) {
            const auto& e = ev[i];
            djplayer::input::InputEvent event{};
            event.timestamp_us = static_cast<int64_t>(e.time.tv_sec) * 1'000'000 + e.time.tv_usec;

            if (e.type == EV_KEY) {
                event.type = e.value ? djplayer::input::InputEventType::ButtonDown
                                     : djplayer::input::InputEventType::ButtonUp;
                event.control = mapKeyCode(e.code);
                event.value = e.value ? 1.0f : 0.0f;

                if (event.control != djplayer::input::PhysicalControl::None) {
                    button_state_[static_cast<size_t>(event.control)] = e.value;
                }
            } else if (e.type == EV_ABS) {
                event.type = djplayer::input::InputEventType::AxisMotion;
                event.control = mapAbsCode(e.code, e.value);
                // Normalize to [-1, 1]
                if (event.control == djplayer::input::PhysicalControl::LeftStickX ||
                    event.control == djplayer::input::PhysicalControl::LeftStickY ||
                    event.control == djplayer::input::PhysicalControl::RightStickX ||
                    event.control == djplayer::input::PhysicalControl::RightStickY) {
                    // Assume 16-bit range [-32768, 32767]
                    event.value = static_cast<float>(e.value) / 32767.0f;
                }
            } else {
                continue;
            }

            if (event.control != djplayer::input::PhysicalControl::None && callback_) {
                callback_(event);
            }
        }
    }
}

djplayer::input::PhysicalControl EvdevInput::mapKeyCode(uint16_t key_code) noexcept {
    // TrimUI Brick Pro button mapping (adjust based on actual device)
    switch (key_code) {
        case BTN_A:          return djplayer::input::PhysicalControl::ButtonA;
        case BTN_B:          return djplayer::input::PhysicalControl::ButtonB;
        case BTN_X:          return djplayer::input::PhysicalControl::ButtonX;
        case BTN_Y:          return djplayer::input::PhysicalControl::ButtonY;
        case BTN_TL:         return djplayer::input::PhysicalControl::L1;
        case BTN_TR:         return djplayer::input::PhysicalControl::R1;
        case BTN_TL2:        return djplayer::input::PhysicalControl::L2;
        case BTN_TR2:        return djplayer::input::PhysicalControl::R2;
        case BTN_THUMBL:     return djplayer::input::PhysicalControl::L3;
        case BTN_THUMBR:     return djplayer::input::PhysicalControl::R3;
        case BTN_START:      return djplayer::input::PhysicalControl::Start;
        case BTN_SELECT:     return djplayer::input::PhysicalControl::Select;
        case BTN_MODE:       return djplayer::input::PhysicalControl::Menu;
        case BTN_DPAD_UP:    return djplayer::input::PhysicalControl::DpadUp;
        case BTN_DPAD_DOWN:  return djplayer::input::PhysicalControl::DpadDown;
        case BTN_DPAD_LEFT:  return djplayer::input::PhysicalControl::DpadLeft;
        case BTN_DPAD_RIGHT: return djplayer::input::PhysicalControl::DpadRight;
        default:             return djplayer::input::PhysicalControl::None;
    }
}

djplayer::input::PhysicalControl EvdevInput::mapAbsCode(uint16_t abs_code, int32_t /*value*/) noexcept {
    switch (abs_code) {
        case ABS_X:  return djplayer::input::PhysicalControl::LeftStickX;
        case ABS_Y:  return djplayer::input::PhysicalControl::LeftStickY;
        case ABS_RX: return djplayer::input::PhysicalControl::RightStickX;
        case ABS_RY: return djplayer::input::PhysicalControl::RightStickY;
        case ABS_Z:  return djplayer::input::PhysicalControl::L2;
        case ABS_RZ: return djplayer::input::PhysicalControl::R2;
        case ABS_HAT0X:
        case ABS_HAT0Y:
            // D-pad as hat - handled via EV_KEY above typically
            return djplayer::input::PhysicalControl::None;
        default:     return djplayer::input::PhysicalControl::None;
    }
}

}  // namespace djplayer::platform