#include "platform/drm/DrmDisplay.h"

#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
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

    // Clean up framebuffer fallback
    if (fb_mmap_) {
        munmap(fb_mmap_, fb_size_);
        fb_mmap_ = nullptr;
    }
    if (fb_fd_ >= 0) {
        close(fb_fd_);
        fb_fd_ = -1;
    }
    fb_size_ = 0;
    fb_pitch_ = 0;
    fb_width_ = 0;
    fb_height_ = 0;
    fb_bpp_ = 32;
    fb_mode_ = false;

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
    , software_buffer_size_(other.software_buffer_size_)
    , fb_fd_(other.fb_fd_)
    , fb_mmap_(other.fb_mmap_)
    , fb_size_(other.fb_size_)
    , fb_pitch_(other.fb_pitch_)
    , fb_width_(other.fb_width_)
    , fb_height_(other.fb_height_)
    , fb_bpp_(other.fb_bpp_)
    , fb_mode_(other.fb_mode_) {
    buffers_[0] = other.buffers_[0];
    buffers_[1] = other.buffers_[1];
    other.fd_ = -1;
    other.initialized_ = false;
    other.buffers_[0] = {};
    other.buffers_[1] = {};
    other.software_buffer_ = nullptr;
    other.software_buffer_size_ = 0;
    other.fb_fd_ = -1;
    other.fb_mmap_ = nullptr;
    other.fb_size_ = 0;
    other.fb_pitch_ = 0;
    other.fb_width_ = 0;
    other.fb_height_ = 0;
    other.fb_bpp_ = 32;
    other.fb_mode_ = false;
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
        fb_fd_ = other.fb_fd_;
        fb_mmap_ = other.fb_mmap_;
        fb_size_ = other.fb_size_;
        fb_pitch_ = other.fb_pitch_;
        fb_width_ = other.fb_width_;
        fb_height_ = other.fb_height_;
        fb_bpp_ = other.fb_bpp_;
        fb_mode_ = other.fb_mode_;
        buffers_[0] = other.buffers_[0];
        buffers_[1] = other.buffers_[1];
        other.fd_ = -1;
        other.initialized_ = false;
        other.buffers_[0] = {};
        other.buffers_[1] = {};
        other.software_buffer_ = nullptr;
        other.software_buffer_size_ = 0;
        other.fb_fd_ = -1;
        other.fb_mmap_ = nullptr;
        other.fb_size_ = 0;
        other.fb_pitch_ = 0;
        other.fb_width_ = 0;
        other.fb_height_ = 0;
        other.fb_bpp_ = 32;
        other.fb_mode_ = false;
    }
    return *this;
}

bool DrmDisplay::initialize(const DrmDisplayConfig& config) {
    config_ = config;
    error_.clear();

    fprintf(stderr, "[DRM] Initializing display: %ux%u, device_index=%d, fbdev_fallback=%d\n",
            config.width, config.height, config.device_index, config.try_fbdev_fallback);
    fflush(stderr);

    // Try DRM devices first (card0, card1, card2). Only accept a device that
    // exposes a usable KMS pipeline (>=1 connector and >=1 CRTC). The TrimUI
    // Brick's card0 reports 0 connectors / 0 CRTCs, so we fall through to the
    // framebuffer fallback below instead of pretending to have a display.
    for (int dev_idx = config.device_index; dev_idx <= config.device_index + 2; ++dev_idx) {
        char device_path[64];
        snprintf(device_path, sizeof(device_path), "/dev/dri/card%d", dev_idx);
        fprintf(stderr, "[DRM] Trying device: %s\n", device_path);
        fflush(stderr);

        fd_ = open(device_path, O_RDWR | O_CLOEXEC);
        if (fd_ < 0) {
            fprintf(stderr, "[DRM]   Failed to open (errno=%d)\n", errno);
            fflush(stderr);
            continue;
        }

        fprintf(stderr, "[DRM]   Device opened, fd=%d\n", fd_);
        fflush(stderr);

        // Check for dumb buffer support
        uint64_t has_dumb = 0;
        int cap_ret = drmGetCap(fd_, DRM_CAP_DUMB_BUFFER, &has_dumb);
        fprintf(stderr, "[DRM]   drmGetCap returned %d, has_dumb=%llu\n",
                cap_ret, (unsigned long long)has_dumb);
        fflush(stderr);

        drmModeRes* res = drmModeGetResources(fd_);
        if (!res) {
            fprintf(stderr, "[DRM]   drmModeGetResources returned NULL\n");
            fflush(stderr);
            close(fd_);
            fd_ = -1;
            continue;
        }

        fprintf(stderr, "[DRM]   Resources: connectors=%d, crtcs=%d, encoders=%d\n",
                res->count_connectors, res->count_crtcs, res->count_encoders);
        fflush(stderr);

        const bool has_display = (res->count_connectors > 0 && res->count_crtcs > 0);
        if (!has_display) {
            fprintf(stderr, "[DRM]   No usable KMS display on this card, trying next\n");
            fflush(stderr);
            drmModeFreeResources(res);
            close(fd_);
            fd_ = -1;
            continue;
        }

        // Allocate the software render target used by SoftwareRenderer.
        software_buffer_size_ = static_cast<size_t>(config_.width) *
                                static_cast<size_t>(config_.height) * 4;
        fprintf(stderr, "[DRM]   Allocating software buffer: %zu bytes (%ux%u)\n",
                software_buffer_size_, config_.width, config_.height);
        fflush(stderr);
        software_buffer_ = static_cast<uint8_t*>(malloc(software_buffer_size_));
        if (!software_buffer_) {
            fprintf(stderr, "[DRM]   ERROR: Failed to allocate software buffer\n");
            fflush(stderr);
            drmModeFreeResources(res);
            close(fd_);
            fd_ = -1;
            continue;
        }
        memset(software_buffer_, 0, software_buffer_size_);
        current_pitch_ = config_.width * 4;

        if (res->count_crtcs > 0) {
            crtc_id_ = res->crtcs[0];
        }
        for (int i = 0; i < res->count_connectors; ++i) {
            drmModeConnector* conn = drmModeGetConnector(fd_, res->connectors[i]);
            if (conn && conn->connection == DRM_MODE_CONNECTED) {
                connector_id_ = conn->connector_id;
                drmModeFreeConnector(conn);
                break;
            }
            if (conn) drmModeFreeConnector(conn);
        }
        drmModeFreeResources(res);

        initialized_ = true;
        error_.clear();
        fprintf(stderr, "[DRM] Using device card%d (KMS, %ux%u)\n",
                dev_idx, config_.width, config_.height);
        fflush(stderr);
        return true;
    }

    // No usable KMS device - fall back to the legacy framebuffer.
    // This is the path NX REDUX / TrimUI actually uses.
    if (config_.try_fbdev_fallback) {
        static const char* const fb_paths[] = {"/dev/fb0", "/dev/fb1"};
        for (const char* fb_path : fb_paths) {
            fprintf(stderr, "[DRM] Trying framebuffer fallback (%s)...\n", fb_path);
            fflush(stderr);

            fb_fd_ = open(fb_path, O_RDWR | O_CLOEXEC);
            if (fb_fd_ < 0) {
                fprintf(stderr, "[DRM]   Failed to open (errno=%d)\n", errno);
                fflush(stderr);
                continue;
            }

            struct fb_fix_screeninfo finfo;
            struct fb_var_screeninfo vinfo;
            memset(&finfo, 0, sizeof(finfo));
            memset(&vinfo, 0, sizeof(vinfo));
            if (ioctl(fb_fd_, FBIOGET_FSCREENINFO, &finfo) != 0 ||
                ioctl(fb_fd_, FBIOGET_VSCREENINFO, &vinfo) != 0) {
                fprintf(stderr, "[DRM]   FBIOGET_*SCREENINFO failed (errno=%d)\n", errno);
                fflush(stderr);
                close(fb_fd_);
                fb_fd_ = -1;
                continue;
            }

            const uint32_t bpp = vinfo.bits_per_pixel;
            fprintf(stderr,
                    "[DRM]   Framebuffer %s: %dx%d, %ubpp, xres_virtual=%d, "
                    "line_length=%u, smem_len=%u\n",
                    fb_path, vinfo.xres, vinfo.yres, bpp,
                    vinfo.xres_virtual, finfo.line_length, finfo.smem_len);
            fflush(stderr);

            if (bpp != 16 && bpp != 24 && bpp != 32) {
                fprintf(stderr, "[DRM]   Unsupported bpp %u, skipping\n", bpp);
                fflush(stderr);
                close(fb_fd_);
                fb_fd_ = -1;
                continue;
            }

            const size_t pitch = finfo.line_length != 0
                ? finfo.line_length
                : static_cast<size_t>(vinfo.xres_virtual) * (bpp / 8);
            const size_t map_size = finfo.smem_len != 0
                ? finfo.smem_len
                : pitch * vinfo.yres_virtual;

            void* mem = mmap(nullptr, map_size, PROT_READ | PROT_WRITE,
                             MAP_SHARED, fb_fd_, 0);
            if (mem == MAP_FAILED) {
                fprintf(stderr, "[DRM]   mmap failed (errno=%d)\n", errno);
                fflush(stderr);
                close(fb_fd_);
                fb_fd_ = -1;
                continue;
            }

            fb_mmap_ = mem;
            fb_size_ = map_size;
            fb_pitch_ = static_cast<uint32_t>(pitch);
            fb_width_ = vinfo.xres;
            fb_height_ = vinfo.yres;
            fb_bpp_ = bpp;

            // Render at the panel's native resolution.
            if (vinfo.xres > 0 && vinfo.yres > 0) {
                config_.width = vinfo.xres;
                config_.height = vinfo.yres;
            }

            software_buffer_size_ = static_cast<size_t>(config_.width) *
                                    static_cast<size_t>(config_.height) * 4;
            software_buffer_ = static_cast<uint8_t*>(malloc(software_buffer_size_));
            if (!software_buffer_) {
                fprintf(stderr, "[DRM]   ERROR: Failed to allocate software buffer\n");
                fflush(stderr);
                munmap(fb_mmap_, fb_size_);
                fb_mmap_ = nullptr;
                fb_size_ = 0;
                close(fb_fd_);
                fb_fd_ = -1;
                continue;
            }
            memset(software_buffer_, 0, software_buffer_size_);
            current_pitch_ = config_.width * 4;

            fb_mode_ = true;
            initialized_ = true;
            error_.clear();
            fprintf(stderr, "[DRM] Framebuffer fallback initialized: %ux%u @ %ubpp\n",
                    config_.width, config_.height, fb_bpp_);
            fflush(stderr);
            return true;
        }
    }

    error_ = "No usable display device found";
    return false;
}

std::optional<DrmBuffer> DrmDisplay::acquireBuffer() noexcept {
    if (!initialized_) return std::nullopt;

    if (fb_mode_) {
        // Framebuffer mode: render to software buffer, then blit to fb on present
        DrmBuffer buf;
        buf.map_ptr = software_buffer_;
        buf.pitch = current_pitch_;
        buf.map_size = software_buffer_size_;
        buf.fb_id = 0;
        buf.handle = 0;
        return buf;
    }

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
    if (!initialized_) return;

    if (fb_mode_ && fb_mmap_ && software_buffer_) {
        // Framebuffer mode: convert the 32-bit XRGB render target into the
        // panel's native pixel format and blit it row by row.
        const uint32_t w = std::min(fb_width_, config_.width);
        const uint32_t h = std::min(fb_height_, config_.height);
        auto* fb = static_cast<uint8_t*>(fb_mmap_);
        const uint8_t* sw = software_buffer_;

        for (uint32_t y = 0; y < h; ++y) {
            const auto* src = reinterpret_cast<const uint32_t*>(
                sw + static_cast<size_t>(y) * current_pitch_);
            uint8_t* dst = fb + static_cast<size_t>(y) * fb_pitch_;

            switch (fb_bpp_) {
                case 32: {
                    auto* d = reinterpret_cast<uint32_t*>(dst);
                    for (uint32_t x = 0; x < w; ++x) {
                        d[x] = src[x];
                    }
                    break;
                }
                case 24: {
                    for (uint32_t x = 0; x < w; ++x) {
                        const uint32_t p = src[x];
                        dst[x * 3 + 0] = static_cast<uint8_t>(p & 0xFF);
                        dst[x * 3 + 1] = static_cast<uint8_t>((p >> 8) & 0xFF);
                        dst[x * 3 + 2] = static_cast<uint8_t>((p >> 16) & 0xFF);
                    }
                    break;
                }
                case 16: {
                    auto* d = reinterpret_cast<uint16_t*>(dst);
                    for (uint32_t x = 0; x < w; ++x) {
                        const uint32_t p = src[x];
                        const uint16_t r5 = static_cast<uint16_t>((p >> 19) & 0x1F);
                        const uint16_t g6 = static_cast<uint16_t>((p >> 10) & 0x3F);
                        const uint16_t b5 = static_cast<uint16_t>((p >> 3) & 0x1F);
                        d[x] = static_cast<uint16_t>((r5 << 11) | (g6 << 5) | b5);
                    }
                    break;
                }
                default:
                    break;
            }
        }
        return;
    }

    if (software_buffer_) {
        // Software KMS fallback: the frame has already been rendered into
        // software_buffer_. No page flip is performed in this path.
        (void)buffer;
        return;
    }

    // Normal dumb buffer path — simply acknowledge the buffer presentation
    (void)buffer;
}

}  // namespace djplayer::platform