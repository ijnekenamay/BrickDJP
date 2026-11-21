#pragma once

#include "core/input/InputTypes.h"

#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include <array>

namespace djplayer::platform {

// evdev input backend for TrimUI Brick Pro
// Reads from /dev/input/event* devices

struct EvdevDevice {
    std::string path;           // /dev/input/eventX
    std::string name;           // Device name from EVIOCGNAME
    uint16_t vendor_id = 0;     // ID_VENDOR
    uint16_t product_id = 0;    // ID_PRODUCT
    uint16_t version = 0;       // ID_VERSION
    bool is_keyboard = false;
    bool is_gamepad = false;
};

class EvdevInput {
public:
    using InputCallback = std::function<void(const djplayer::input::InputEvent&)>;

    EvdevInput() = default;
    ~EvdevInput();

    EvdevInput(const EvdevInput&) = delete;
    EvdevInput& operator=(const EvdevInput&) = delete;

    // Scan for input devices and open gamepad/joystick
    [[nodiscard]] bool initialize(const std::string& device_path = "");
    void shutdown() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }

    // Set callback for input events
    void setCallback(InputCallback cb) noexcept { callback_ = std::move(cb); }

    // Map evdev key codes to PhysicalControl
    [[nodiscard]] static djplayer::input::PhysicalControl mapKeyCode(uint16_t key_code) noexcept;
    [[nodiscard]] static djplayer::input::PhysicalControl mapAbsCode(uint16_t abs_code, int32_t value) noexcept;

    [[nodiscard]] const char* lastError() const noexcept { return error_.c_str(); }

private:
    void runPollThread() noexcept;
    bool openDevice(const std::string& path);
    void closeDevice() noexcept;

    int fd_ = -1;
    std::string device_path_;
    std::string error_;

    std::thread poll_thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> initialized_{false};

    InputCallback callback_;

    // Button state tracking for repeat events
    std::array<bool, static_cast<size_t>(djplayer::input::PhysicalControl::Count)> button_state_{};
};

}  // namespace djplayer::platform