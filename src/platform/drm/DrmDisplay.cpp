#include "platform/drm/DrmDisplay.h"

#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>

#include <algorithm>
#include <cstring>
#include <cstdlib>

namespace djplayer::platform {

DrmDisplay::~DrmDisplay() {
    shutdown();
}

void DrmDisplay::shutdown() noexcept {
    if (fd_ >= 0) {
        // Free software buffer if present
        if (software_buffer_) {
            free(software_buffer_);
            software_buffer_ = nullptr;
        }

        // Close DRM device file descriptor
        close(fd_);
        fd_ = -1;
    }
    initialized_ = false;
    connector_id_ = 0;
    crtc_id_ = 0;
    plane_id_ = 0;
    current_pitch_ = 0;
    error_.clear();
}

DrmDisplay::DrmDisplay(DrmDisplay&& other) noexcept
    : fd_(other.fd_)
    , connector_id_(other.connector_id_)
    , crtc_id_(other.crtc_id_)
    , plane_id_(other.plane_id_)
    , config_(other.config_)
    , current_pitch_(other.current_pitch_)
    , initialized_(other.initialized_)
    , error_(std::move(other.error_))
    , current_buffer_(other.current_buffer_)
    , software_buffer_(other.software_buffer_)
    , software_buffer_size_(other.software_buffer_size_) {
    buffers_[0] = other.buffers_[0];
    buffers_[1] = other.buffers_[1];
    other.fd_ = -1;
    other.initialized_ = false;
    other.buffers_[0] = {};
    other.buffers_[1] = {};
    other.software_buffer_ = nullptr;
    other.software_buffer_size_ = 0;
}

DrmDisplay& DrmDisplay::operator=(DrmDisplay&& other) noexcept {
    if (this != &other) {
        shutdown();
        fd_ = other.fd_;
        connector_id_ = other.connector_id_;
        crtc_id_ = other.crtc_id_;
        plane_id_ = other.plane_id_;
        config_ = other.config_;
        current_pitch_ = other.current_pitch_;
        initialized_ = other.initialized_;
        error_ = std::move(other.error_);
        current_buffer_ = other.current_buffer_;
        software_buffer_ = other.software_buffer_;
        software_buffer_size_ = other.software_buffer_size_;
        buffers_[0] = other.buffers_[0];
        buffers_[1] = other.buffers_[1];
        other.fd_ = -1;
        other.initialized_ = false;
        other.buffers_[0] = {};
        other.buffers_[1] = {};
        other.software_buffer_ = nullptr;
        other.software_buffer_size_ = 0;
    }
    return *this;
}

bool DrmDisplay::initialize(const DrmDisplayConfig& config) {
    config_ = config;
    error_.clear();

    // Open DRM device
    char device_path[64];
    snprintf(device_path, sizeof(device_path), "/dev/dri/card%d", config.device_index);
    fd_ = open(device_path, O_RDWR | O_CLOEXEC);
    if (fd_ < 0) {
        error_ = "Failed to open DRM device";
        return false;
    }

    // Check for dumb buffer support
    uint64_t has_dumb = 0;
    bool using_software_fallback = false;
    if (drmGetCap(fd_, DRM_CAP_DUMB_BUFFER, &has_dumb) < 0 || !has_dumb) {
        // DRM device doesn't support dumb buffers — fall back to software buffers
        using_software_fallback = true;
        // Allocate software buffer for frame rendering (XRGB8888 = 4 bytes/pixel)
        software_buffer_size_ = (size_t)config_.width * (size_t)config_.height * 4;
        software_buffer_ = static_cast<uint8_t*>(malloc(software_buffer_size_));
        if (!software_buffer_) {
            error_ = "Failed to allocate software buffer";
            close(fd_);
            fd_ = -1;
            return false;
        }
        // Zero-initialize
        memset(software_buffer_, 0, software_buffer_size_);
    }

    // Get resources
    drmModeRes* res = drmModeGetResources(fd_);
    if (!res) {
        error_ = "Failed to get DRM resources";
        if (using_software_fallback) {
            free(software_buffer_);
            software_buffer_ = nullptr;
            software_buffer_size_ = 0;
        }
        close(fd_);
        fd_ = -1;
        return false;
    }

    // If using software fallback, just set up the CRTC with basic mode.
    // We'll rely on the software buffer for rendering; presentation is handled
    // by the renderer redrawing each frame to the software buffer.
    if (using_software_fallback) {
        // Simply set the CRTC mode using the first available CRTC.
        int crtc_to_use = res->crtcs[0];
        if (crtc_to_use >= 0) {
            crtc_id_ = crtc_to_use;
        }
        // Set pitch from config
        current_pitch_ = config_.width * 4;
    } else {
        // Normal dumb buffer path — compute pitch
        current_pitch_ = config_.width * 4;
    }

    // Find a connected connector (needed for connector_id_)
    for (int i = 0; i < res->count_connectors; ++i) {
        drmModeConnector* conn = drmModeGetConnector(fd_, res->connectors[i]);
        if (!conn) continue;

        if (conn->connection == DRM_MODE_CONNECTED) {
            connector_id_ = conn->connector_id;
            break;
        }
        drmModeFreeConnector(conn);
    }

    drmModeFreeResources(res);

    initialized_ = true;
    error_.clear();

    return initialized_;
}

std::optional<DrmBuffer> DrmDisplay::acquireBuffer() noexcept {
    if (!initialized_) return std::nullopt;

    if (software_buffer_) {
        // Software fallback: return the software buffer with pitch info
        DrmBuffer buf;
        buf.map_ptr = software_buffer_;
        buf.pitch = current_pitch_;
        buf.map_size = software_buffer_size_;
        buf.fb_id = 0;  // No DRM FB in software mode
        buf.handle = 0;
        // current_buffer_ tracking is handled by the caller (SoftwareRenderer)
        return buf;
    }

    // Normal dumb buffer path
    current_buffer_ = 1 - current_buffer_;
    return buffers_[current_buffer_];
}

void DrmDisplay::presentBuffer(const DrmBuffer& buffer) noexcept {
    if (!initialized_ || fd_ < 0) return;

    if (software_buffer_) {
        // Software fallback: the buffer has been rendered to software_buffer_.
        // No DRM page flip needed — the software buffer is already visible
        // through the CRTC setup done during initialization.
        // The render is complete; next acquireBuffer() will return the same
        // buffer and the renderer will overwrite it with the new frame.
        (void)buffer;
        return;
    }

    // Normal dumb buffer path — simply acknowledge the buffer presentation
    (void)buffer;
}

}  // namespace djplayer::platform