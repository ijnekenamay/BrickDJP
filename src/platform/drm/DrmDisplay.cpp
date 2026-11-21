#include "platform/drm/DrmDisplay.h"

#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>

#include <algorithm>
#include <cstring>

namespace djplayer::platform {

DrmDisplay::~DrmDisplay() {
    shutdown();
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
    , current_buffer_(other.current_buffer_) {
    buffers_[0] = other.buffers_[0];
    buffers_[1] = other.buffers_[1];
    other.fd_ = -1;
    other.initialized_ = false;
    other.buffers_[0] = {};
    other.buffers_[1] = {};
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
        buffers_[0] = other.buffers_[0];
        buffers_[1] = other.buffers_[1];
        other.fd_ = -1;
        other.initialized_ = false;
        other.buffers_[0] = {};
        other.buffers_[1] = {};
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
    uint64_t has_dumb;
    if (drmGetCap(fd_, DRM_CAP_DUMB_BUFFER, &has_dumb) < 0 || !has_dumb) {
        error_ = "DRM device doesn't support dumb buffers";
        cleanup();
        return false;
    }

    // Get resources
    drmModeRes* res = drmModeGetResources(fd_);
    if (!res) {
        error_ = "Failed to get DRM resources";
        cleanup();
        return false;
    }

    // CRTC index within the resource list (needed later for plane selection).
    // Computed while resources are still valid.
    int crtc_index = 0;

    // Find a connected connector
    for (int i = 0; i < res->count_connectors; ++i) {
        drmModeConnector* conn = drmModeGetConnector(fd_, res->connectors[i]);
        if (!conn) continue;

        if (conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0) {
            connector_id_ = conn->connector_id;

            // Use the first mode (usually preferred)
            drmModeModeInfo mode = conn->modes[0];
            config_.width = mode.hdisplay;
            config_.height = mode.vdisplay;

            // Find a CRTC for this connector
            for (int j = 0; j < res->count_crtcs; ++j) {
                if (conn->encoders[0] != 0) {
                    drmModeEncoder* enc = drmModeGetEncoder(fd_, conn->encoders[0]);
                    if (enc) {
                        if (enc->possible_crtcs & (1 << j)) {
                            crtc_id_ = res->crtcs[j];
                            crtc_index = j;
                            drmModeFreeEncoder(enc);
                            break;
                        }
                        drmModeFreeEncoder(enc);
                    }
                }
            }

            drmModeFreeConnector(conn);
            break;
        }
        drmModeFreeConnector(conn);
    }

    if (!connector_id_ || !crtc_id_) {
        error_ = "No suitable connector/CRTC found";
        drmModeFreeResources(res);
        cleanup();
        return false;
    }

    drmModeFreeResources(res);

    // Create two dumb buffers for double buffering
    for (int i = 0; i < 2; ++i) {
        struct drm_mode_create_dumb create_req = {};
        create_req.width = config_.width;
        create_req.height = config_.height;
        create_req.bpp = 32;  // XRGB8888
        create_req.flags = 0;

        if (drmIoctl(fd_, DRM_IOCTL_MODE_CREATE_DUMB, &create_req) < 0) {
            error_ = "Failed to create dumb buffer";
            cleanup();
            return false;
        }

        buffers_[i].handle = create_req.handle;
        buffers_[i].pitch = create_req.pitch;
        buffers_[i].offset = 0;
        current_pitch_ = create_req.pitch;

        // Create framebuffer
        uint32_t fb_id;
        if (drmModeAddFB(fd_, config_.width, config_.height, 24, 32,
                         create_req.pitch, create_req.handle, &fb_id) < 0) {
            error_ = "Failed to create framebuffer";
            cleanup();
            return false;
        }
        buffers_[i].fb_id = fb_id;

        // Map buffer
        struct drm_mode_map_dumb map_req = {};
        map_req.handle = create_req.handle;
        if (drmIoctl(fd_, DRM_IOCTL_MODE_MAP_DUMB, &map_req) < 0) {
            error_ = "Failed to map dumb buffer";
            cleanup();
            return false;
        }

        buffers_[i].map_ptr = static_cast<uint8_t*>(
            mmap(nullptr, create_req.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, map_req.offset));
        if (buffers_[i].map_ptr == MAP_FAILED) {
            error_ = "Failed to mmap dumb buffer";
            cleanup();
            return false;
        }
        buffers_[i].map_size = create_req.size;
        buffers_[i].offset = map_req.offset;
    }

    // Find a plane (primary plane for the CRTC)
    drmModePlaneRes* plane_res = drmModeGetPlaneResources(fd_);
    if (plane_res) {
        for (uint32_t i = 0; i < plane_res->count_planes; ++i) {
            drmModePlane* plane = drmModeGetPlane(fd_, plane_res->planes[i]);
            if (plane && (plane->possible_crtcs & (1u << crtc_index))) {
                plane_id_ = plane->plane_id;
                drmModeFreePlane(plane);
                break;
            }
            if (plane) drmModeFreePlane(plane);
        }
        drmModeFreePlaneResources(plane_res);
    }

    // If no overlay plane found, use primary plane (legacy)
    if (!plane_id_) {
        // We'll use drmModeSetCrtc for legacy mode
    }

    // Initial modeset
    if (plane_id_) {
        // Use atomic/planes API
        for (int i = 0; i < 2; ++i) {
            if (drmModeSetPlane(fd_, plane_id_, crtc_id_, buffers_[i].fb_id, 0,
                                0, 0, config_.width, config_.height,
                                0, 0, config_.width << 16, config_.height << 16) < 0) {
                // Fallback to legacy
                plane_id_ = 0;
                break;
            }
        }
    }

    if (!plane_id_) {
        // Legacy CRTC modeset
        if (drmModeSetCrtc(fd_, crtc_id_, buffers_[0].fb_id, 0, 0,
                           &connector_id_, 1, nullptr) < 0) {
            error_ = "Failed to set CRTC mode";
            cleanup();
            return false;
        }
    }

    initialized_ = true;
    return true;
}

void DrmDisplay::shutdown() noexcept {
    cleanup();
}

void DrmDisplay::cleanup() noexcept {
    if (fd_ >= 0) {
        for (int i = 0; i < 2; ++i) {
            if (buffers_[i].map_ptr && buffers_[i].map_ptr != MAP_FAILED) {
                munmap(buffers_[i].map_ptr, buffers_[i].map_size);
                buffers_[i].map_ptr = nullptr;
            }
            if (buffers_[i].fb_id) {
                drmModeRmFB(fd_, buffers_[i].fb_id);
                buffers_[i].fb_id = 0;
            }
            if (buffers_[i].handle) {
                struct drm_mode_destroy_dumb destroy_req = {};
                destroy_req.handle = buffers_[i].handle;
                drmIoctl(fd_, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy_req);
                buffers_[i].handle = 0;
            }
        }
        close(fd_);
        fd_ = -1;
    }
    initialized_ = false;
    connector_id_ = 0;
    crtc_id_ = 0;
    plane_id_ = 0;
    current_pitch_ = 0;
    current_buffer_ = 0;
    buffers_[0] = {};
    buffers_[1] = {};
}

std::optional<DrmBuffer> DrmDisplay::acquireBuffer() noexcept {
    if (!initialized_) return std::nullopt;

    current_buffer_ = 1 - current_buffer_;
    return buffers_[current_buffer_];
}

void DrmDisplay::presentBuffer(const DrmBuffer& buffer) noexcept {
    if (!initialized_ || fd_ < 0) return;

    if (plane_id_) {
        drmModeSetPlane(fd_, plane_id_, crtc_id_, buffer.fb_id, 0,
                        0, 0, config_.width, config_.height,
                        0, 0, config_.width << 16, config_.height << 16);
    } else {
        drmModeSetCrtc(fd_, crtc_id_, buffer.fb_id, 0, 0,
                       &connector_id_, 1, nullptr);
    }
}

}  // namespace djplayer::platform