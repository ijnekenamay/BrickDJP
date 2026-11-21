#pragma once

#include <cstdint>
#include <string>
#include <optional>

namespace djplayer::platform {

// DRM/KMS display backend for TrimUI Brick Pro (720x480)
// Uses direct framebuffer access via /dev/dri/card0

struct DrmDisplayConfig {
    uint32_t width = 720;
    uint32_t height = 480;
    uint32_t format = 0x34325258;  // XR24 (XRGB8888)
    int device_index = 0;  // /dev/dri/card0
};

struct DrmBuffer {
    uint32_t fb_id = 0;
    uint32_t handle = 0;
    uint32_t pitch = 0;
    uint32_t offset = 0;
    uint8_t* map_ptr = nullptr;
    size_t map_size = 0;
};

class DrmDisplay {
public:
    DrmDisplay() = default;
    ~DrmDisplay();

    DrmDisplay(const DrmDisplay&) = delete;
    DrmDisplay& operator=(const DrmDisplay&) = delete;

    DrmDisplay(DrmDisplay&&) noexcept;
    DrmDisplay& operator=(DrmDisplay&&) noexcept;

    [[nodiscard]] bool initialize(const DrmDisplayConfig& config = {});
    void shutdown() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }

    // Get a buffer for rendering (double-buffered)
    [[nodiscard]] std::optional<DrmBuffer> acquireBuffer() noexcept;

    // Present the rendered buffer to screen
    void presentBuffer(const DrmBuffer& buffer) noexcept;

    [[nodiscard]] uint32_t width() const noexcept { return config_.width; }
    [[nodiscard]] uint32_t height() const noexcept { return config_.height; }
    [[nodiscard]] uint32_t pitch() const noexcept { return current_pitch_; }

    [[nodiscard]] const char* lastError() const noexcept { return error_.c_str(); }

private:
    void cleanup() noexcept;

    int fd_ = -1;
    uint32_t connector_id_ = 0;
    uint32_t crtc_id_ = 0;
    uint32_t plane_id_ = 0;
    DrmDisplayConfig config_;
    uint32_t current_pitch_ = 0;
    bool initialized_ = false;
    std::string error_;

    // Double buffering
    DrmBuffer buffers_[2];
    int current_buffer_ = 0;

    // Software buffer fallback (when dumb buffers not supported)
    uint8_t* software_buffer_ = nullptr;
    size_t software_buffer_size_ = 0;
};

}  // namespace djplayer::platform