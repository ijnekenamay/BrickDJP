#pragma once

#include <cstdint>
#include <string>
#include <optional>

namespace djplayer::platform {

// DRM/KMS display backend for TrimUI Brick Pro (720x480)
// Uses direct framebuffer access via /dev/dri/card0
// Falls back to /dev/fb0 on systems without KMS (e.g., NX REDUX)

struct DrmDisplayConfig {
    uint32_t width = 1024;
    uint32_t height = 768;
    uint32_t format = 0x34325258;  // XR24 (XRGB8888)
    int device_index = 0;  // /dev/dri/card0
    bool try_fbdev_fallback = true;  // Try /dev/fb0 if DRM fails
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

    // Framebuffer fallback (/dev/fb0)
    int fb_fd_ = -1;
    void* fb_mmap_ = nullptr;
    size_t fb_size_ = 0;
    uint32_t fb_pitch_ = 0;
    uint32_t fb_width_ = 0;
    uint32_t fb_height_ = 0;
    uint32_t fb_bpp_ = 32;
    bool fb_mode_ = false;
};

}  // namespace djplayer::platform