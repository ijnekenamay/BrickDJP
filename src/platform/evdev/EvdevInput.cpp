#include "platform/evdev/EvdevInput.h"

#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <dirent.h>
#include <cstring>
#include <poll.h>
#include <cctype>

#include <algorithm>

namespace djplayer::platform {

namespace {

inline bool testBit(const uint8_t* bits, int bit) noexcept {
    return (bits[bit / 8] & (1u << (bit % 8))) != 0;
}

std::string toLower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// Information gathered about a single /dev/input/eventX node.
struct EventDevInfo {
    std::string path;
    std::string name;
    bool has_key = false;
    bool has_abs = false;
    bool has_gamepad_button = false;
    int key_count = 0;
    int abs_count = 0;
    int score = -1000000;
};

// Inspect a device without keeping it open. Device selection is capability
// based (not name based) because the TrimUI Brick's controller is not
// guaranteed to be called "gamepad".
bool inspectEventDevice(const std::string& path, EventDevInfo& info) {
    info.path = path;
    info.name.clear();
    info.has_key = info.has_abs = info.has_gamepad_button = false;
    info.key_count = info.abs_count = 0;

    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        return false;
    }

    char name[256] = {0};
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0) {
        info.name = name;
    }

    uint8_t evbits[EV_MAX / 8 + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) < 0) {
        close(fd);
        return false;
    }
    info.has_key = testBit(evbits, EV_KEY);
    info.has_abs = testBit(evbits, EV_ABS);

    uint8_t keybits[KEY_MAX / 8 + 1] = {0};
    if (info.has_key &&
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) >= 0) {
        for (int k = 0; k <= KEY_MAX; ++k) {
            if (!testBit(keybits, k)) continue;
            ++info.key_count;
            if (k == BTN_SOUTH || k == BTN_GAMEPAD || k == BTN_A ||
                k == BTN_EAST || k == BTN_NORTH || k == BTN_WEST) {
                info.has_gamepad_button = true;
            }
        }
    }

    uint8_t absbits[ABS_MAX / 8 + 1] = {0};
    if (info.has_abs &&
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits) >= 0) {
        for (int a = 0; a <= ABS_MAX; ++a) {
            if (testBit(absbits, a)) ++info.abs_count;
        }
    }

    close(fd);

    // Score: gamepad buttons and analog axes are the strongest signals,
    // followed by the number of usable keys, followed by name hints.
    int score = 0;
    if (info.has_gamepad_button) score += 1000;
    if (info.has_abs) score += 200;
    score += std::min(info.key_count, 200);

    const std::string lower = toLower(info.name);
    auto contains = [&lower](const char* needle) {
        return lower.find(needle) != std::string::npos;
    };
    if (contains("gamepad") || contains("joystick") || contains("controller")) {
        score += 500;
    }
    if (contains("gpio-keys") || contains("gpio_keys") || contains("gpio")) {
        score += 300;
    }
    if (contains("keyboard")) score += 60;
    // Devices we never want to pick as the primary controller.
    if (contains("power") || contains("volume") || contains("hdmi") ||
        contains("headphone") || contains("jack") || contains("lid") ||
        contains("sleep")) {
        score -= 2000;
    }

    info.score = score;
    return info.has_key || info.has_abs;
}

}  // namespace

EvdevInput::~EvdevInput() {
    shutdown();
}

bool EvdevInput::initialize(const std::string& device_path) {
    error_.clear();

    fprintf(stderr, "[EVDEV] Initializing input...\n");
    fflush(stderr);

    if (!device_path.empty()) {
        fprintf(stderr, "[EVDEV] Using specified device: %s\n", device_path.c_str());
        fflush(stderr);
        if (!openDevice(device_path)) {
            error_ = "Failed to open input device: " + device_path;
            return false;
        }
    } else {
        fprintf(stderr, "[EVDEV] Scanning /dev/input for a controller...\n");
        fflush(stderr);

        DIR* dir = opendir("/dev/input");
        if (!dir) {
            error_ = "Failed to open /dev/input";
            fprintf(stderr, "[EVDEV] ERROR: %s\n", error_.c_str());
            fflush(stderr);
            return false;
        }

        EventDevInfo best;
        bool have_best = false;

        struct dirent* entry;
        while ((entry = readdir(dir)) != nullptr) {
            if (strncmp(entry->d_name, "event", 5) != 0) continue;

            EventDevInfo info;
            const std::string path = "/dev/input/" + std::string(entry->d_name);
            if (!inspectEventDevice(path, info)) {
                fprintf(stderr, "[EVDEV]   %s: not readable\n", path.c_str());
                fflush(stderr);
                continue;
            }

            fprintf(stderr,
                    "[EVDEV]   %s: name='%s' key=%d abs=%d gamepad_btn=%d "
                    "keys=%d axes=%d score=%d\n",
                    path.c_str(), info.name.c_str(), info.has_key ? 1 : 0,
                    info.has_abs ? 1 : 0, info.has_gamepad_button ? 1 : 0,
                    info.key_count, info.abs_count, info.score);
            fflush(stderr);

            if (!have_best || info.score > best.score) {
                best = info;
                have_best = true;
            }
        }
        closedir(dir);

        if (!have_best || best.score <= 0) {
            error_ = "No suitable input device found";
            fprintf(stderr, "[EVDEV] ERROR: %s\n", error_.c_str());
            fflush(stderr);
            return false;
        }

        fprintf(stderr, "[EVDEV] Selected %s ('%s', score=%d)\n",
                best.path.c_str(), best.name.c_str(), best.score);
        fflush(stderr);

        if (!openDevice(best.path)) {
            error_ = "Failed to open selected input device: " + best.path;
            fprintf(stderr, "[EVDEV] ERROR: %s\n", error_.c_str());
            fflush(stderr);
            return false;
        }
    }

    // Start polling thread
    running_.store(true);
    poll_thread_ = std::thread(&EvdevInput::runPollThread, this);
    initialized_.store(true);
    fprintf(stderr, "[EVDEV] Input initialized successfully (%s)\n",
            device_path_.c_str());
    fflush(stderr);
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

    // Check capabilities: accept any device that can produce key or axis
    // events. Requiring both EV_KEY and EV_ABS rejected gpio-keys devices.
    uint8_t ev_bit[EV_MAX / 8 + 1] = {0};
    if (ioctl(fd_, EVIOCGBIT(0, sizeof(ev_bit)), ev_bit) < 0) {
        close(fd_);
        fd_ = -1;
        return false;
    }

    const bool has_key = testBit(ev_bit, EV_KEY);
    const bool has_abs = testBit(ev_bit, EV_ABS);
    if (!has_key && !has_abs) {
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
                // value 2 is kernel autorepeat; InputProcessor generates its
                // own repeat timing, so ignore it here.
                if (e.value == 2) continue;

                event.type = e.value ? djplayer::input::InputEventType::ButtonDown
                                     : djplayer::input::InputEventType::ButtonUp;
                event.control = mapKeyCode(e.code);
                event.value = e.value ? 1.0f : 0.0f;

                if (event.control != djplayer::input::PhysicalControl::None) {
                    button_state_[static_cast<size_t>(event.control)] = (e.value != 0);
                }
            } else if (e.type == EV_ABS) {
                using PC = djplayer::input::PhysicalControl;

                // D-pads exposed as hat switches (ABS_HAT0X/Y) are not
                // absolute axes we care about; translate them to button
                // press/release events instead.
                if (e.code == ABS_HAT0X || e.code == ABS_HAT0Y) {
                    const PC neg = (e.code == ABS_HAT0X) ? PC::DpadLeft : PC::DpadUp;
                    const PC pos = (e.code == ABS_HAT0X) ? PC::DpadRight : PC::DpadDown;
                    auto emit = [&](PC ctl, float value) {
                        if (ctl == PC::None || !callback_) return;
                        djplayer::input::InputEvent he{};
                        he.timestamp_us = event.timestamp_us;
                        he.control = ctl;
                        he.type = value > 0.0f
                            ? djplayer::input::InputEventType::ButtonDown
                            : djplayer::input::InputEventType::ButtonUp;
                        he.value = value;
                        callback_(he);
                    };
                    if (e.value < 0) {
                        emit(neg, 1.0f);
                        emit(pos, 0.0f);
                    } else if (e.value > 0) {
                        emit(pos, 1.0f);
                        emit(neg, 0.0f);
                    } else {
                        emit(neg, 0.0f);
                        emit(pos, 0.0f);
                    }
                    continue;
                }

                event.type = djplayer::input::InputEventType::AxisMotion;
                event.control = mapAbsCode(e.code, e.value);
                if (event.control == PC::LeftStickX ||
                    event.control == PC::LeftStickY ||
                    event.control == PC::RightStickX ||
                    event.control == PC::RightStickY) {
                    // Normalize using the axis' reported range when available.
                    struct input_absinfo ai;
                    if (ioctl(fd_, EVIOCGABS(e.code), &ai) == 0 &&
                        ai.maximum > ai.minimum) {
                        const float v = 2.0f *
                            static_cast<float>(e.value - ai.minimum) /
                            static_cast<float>(ai.maximum - ai.minimum) - 1.0f;
                        event.value = std::clamp(v, -1.0f, 1.0f);
                    } else {
                        event.value = std::clamp(
                            static_cast<float>(e.value) / 32767.0f, -1.0f, 1.0f);
                    }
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
    using PC = djplayer::input::PhysicalControl;
    switch (key_code) {
        // Gamepad-style key codes (BTN_*)
        case BTN_A:          return PC::ButtonA;
        case BTN_B:          return PC::ButtonB;
        case BTN_X:          return PC::ButtonX;
        case BTN_Y:          return PC::ButtonY;
        case BTN_TL:         return PC::L1;
        case BTN_TR:         return PC::R1;
        case BTN_TL2:        return PC::L2;
        case BTN_TR2:        return PC::R2;
        case BTN_THUMBL:     return PC::L3;
        case BTN_THUMBR:     return PC::R3;
        case BTN_START:      return PC::Start;
        case BTN_SELECT:     return PC::Select;
        case BTN_MODE:       return PC::Menu;
        case BTN_DPAD_UP:    return PC::DpadUp;
        case BTN_DPAD_DOWN:  return PC::DpadDown;
        case BTN_DPAD_LEFT:  return PC::DpadLeft;
        case BTN_DPAD_RIGHT: return PC::DpadRight;

        // Keyboard-style key codes (used by gpio-keys style devices and/or
        // gptokeyb virtual keyboards). Keep these as a fallback so the app is
        // usable even when the controller enumerates as a keyboard.
        case KEY_UP:         return PC::DpadUp;
        case KEY_DOWN:       return PC::DpadDown;
        case KEY_LEFT:       return PC::DpadLeft;
        case KEY_RIGHT:      return PC::DpadRight;
        case KEY_ENTER:
        case KEY_KPENTER:
        case KEY_SPACE:      return PC::ButtonA;
        case KEY_ESC:
        case KEY_BACKSPACE:  return PC::ButtonB;
        case KEY_LEFTSHIFT:  return PC::L1;
        case KEY_RIGHTSHIFT: return PC::R1;
        case KEY_LEFTCTRL:   return PC::L2;
        case KEY_LEFTALT:    return PC::ButtonX;
        case KEY_TAB:        return PC::ButtonY;
        default:             return PC::None;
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