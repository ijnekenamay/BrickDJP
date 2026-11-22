#include "platform/alsa/AlsaAudioOutput.h"

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace djplayer::platform {

AlsaAudioOutput::~AlsaAudioOutput() {
    stop();
    if (pcm_handle_) {
        snd_pcm_close(pcm_handle_);
        pcm_handle_ = nullptr;
    }
}

bool AlsaAudioOutput::open(const audio::AudioConfig& config) {
    error_.clear();

    config_.sample_rate = config.sample_rate;
    config_.channels = config.channel_count;
    config_.buffer_frames = config.buffer_frames;
    config_.periods = 4;
    config_.device = config.device;

    if (config_.channels == 0) {
        config_.channels = 2;
    }
    if (config_.buffer_frames == 0) {
        config_.buffer_frames = 1024;
    }

    fprintf(stderr, "[ALSA] Opening device: %s\n", config_.device.c_str());
    fflush(stderr);

    // Blocking mode: snd_pcm_writei() waits for free space instead of returning
    // -EAGAIN. This keeps the write loop simple and avoids busy polling.
    int err = snd_pcm_open(&pcm_handle_, config_.device.c_str(),
                           SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) {
        error_ = "ALSA: Failed to open PCM device: " + std::string(snd_strerror(err));
        fprintf(stderr, "[ALSA] ERROR: %s\n", error_.c_str());
        fflush(stderr);
        return false;
    }
    fprintf(stderr, "[ALSA] Device opened successfully\n");
    fflush(stderr);

    // Try formats in order of preference.
    //
    // FLOAT_LE and S32_LE have an unambiguous byte layout. S16_LE is also
    // unambiguous and is preferred over S24_LE because the Allwinner
    // "audiocodec" 24-bit mode is hardware-specific (MSB-aligned in a 32-bit
    // slot in some BSPs), while ALSA's S24_LE is documented as LSB-aligned.
    // Using S16_LE avoids a 48 dB gain error if the driver disagrees with the
    // ALSA layout. S24_LE remains a last resort.
    static const snd_pcm_format_t preferred_formats[] = {
        SND_PCM_FORMAT_FLOAT_LE,
        SND_PCM_FORMAT_S32_LE,
        SND_PCM_FORMAT_S16_LE,
        SND_PCM_FORMAT_S24_LE,
    };
    static const char* const format_names[] = {
        "FLOAT_LE", "S32_LE", "S16_LE", "S24_LE"
    };

    bool format_ok = false;
    std::size_t format_index = 0;
    for (std::size_t i = 0; i < sizeof(preferred_formats) / sizeof(preferred_formats[0]); ++i) {
        snd_pcm_format_t fmt = preferred_formats[i];
        fprintf(stderr, "[ALSA] Trying format: %s... ", format_names[i]);
        fflush(stderr);
        if (tryFormat(fmt)) {
            hw_format_ = fmt;
            format_index = i;
            format_ok = true;
            fprintf(stderr, "success\n");
            fflush(stderr);
            break;
        }
        fprintf(stderr, "failed\n");
        fflush(stderr);
    }

    if (!format_ok) {
        error_ = "ALSA: No supported format found";
        fprintf(stderr, "[ALSA] ERROR: %s\n", error_.c_str());
        fflush(stderr);
        snd_pcm_close(pcm_handle_);
        pcm_handle_ = nullptr;
        return false;
    }

    // Physical width, not valid width: S24_LE is a 4-byte container.
    int phys_bits = snd_pcm_format_physical_width(hw_format_);
    if (phys_bits <= 0) {
        phys_bits = 32;
    }
    hw_bytes_per_sample_ = static_cast<std::size_t>(phys_bits) / 8;

    if (period_frames_ == 0) {
        period_frames_ = config_.buffer_frames;
    }
    if (buffer_frames_ == 0) {
        buffer_frames_ = period_frames_ * config_.periods;
    }

    info_.name = "alsa:" + config_.device;
    info_.sample_rate = config_.sample_rate;
    info_.channel_count = config_.channels;
    info_.valid_bits = static_cast<std::uint16_t>(snd_pcm_format_width(hw_format_));
    info_.buffer_frames = static_cast<std::uint32_t>(buffer_frames_);
    info_.is_float = (hw_format_ == SND_PCM_FORMAT_FLOAT_LE);

    // Allocate the render + hardware-conversion scratch buffers once.
    const std::size_t samples_per_period =
        static_cast<std::size_t>(period_frames_) * config_.channels;
    float_buffer_.assign(samples_per_period, 0.0f);
    write_buffer_.assign(samples_per_period * hw_bytes_per_sample_, 0);

    fprintf(stderr,
            "[ALSA] Initialized: format=%s, rate=%u, channels=%u, period=%lu, "
            "buffer=%lu, hw_bps=%zu\n",
            format_names[format_index], config_.sample_rate, config_.channels,
            (unsigned long)period_frames_, (unsigned long)buffer_frames_,
            hw_bytes_per_sample_);
    fflush(stderr);

    return true;
}

bool AlsaAudioOutput::tryFormat(snd_pcm_format_t fmt) noexcept {
    snd_pcm_hw_params_t* hw_params = nullptr;
    snd_pcm_hw_params_alloca(&hw_params);

    fprintf(stderr, "[ALSA]   tryFormat(%s): hw_params_any... ",
            snd_pcm_format_name(fmt));
    fflush(stderr);
    int err = snd_pcm_hw_params_any(pcm_handle_, hw_params);
    if (err < 0) {
        fprintf(stderr, "failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    // Always RW access. mmap is only usable for float32 here and switching
    // access modes after hw_params is applied is not allowed.
    err = snd_pcm_hw_params_set_access(pcm_handle_, hw_params,
                                       SND_PCM_ACCESS_RW_INTERLEAVED);
    if (err < 0) {
        fprintf(stderr, "set_access failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    err = snd_pcm_hw_params_set_format(pcm_handle_, hw_params, fmt);
    if (err < 0) {
        fprintf(stderr, "set_format failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    err = snd_pcm_hw_params_set_channels(pcm_handle_, hw_params, config_.channels);
    if (err < 0) {
        fprintf(stderr, "set_channels failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    unsigned int rate = config_.sample_rate;
    int dir = 0;
    err = snd_pcm_hw_params_set_rate_near(pcm_handle_, hw_params, &rate, &dir);
    if (err < 0 || rate != config_.sample_rate) {
        fprintf(stderr, "set_rate failed: %s (got %u)\n", snd_strerror(err), rate);
        fflush(stderr);
        return false;
    }

    snd_pcm_uframes_t period_size = config_.buffer_frames;
    dir = 0;
    err = snd_pcm_hw_params_set_period_size_near(pcm_handle_, hw_params,
                                                 &period_size, &dir);
    if (err < 0) {
        fprintf(stderr, "set_period_size failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    snd_pcm_uframes_t buffer_size = period_size * config_.periods;
    err = snd_pcm_hw_params_set_buffer_size_near(pcm_handle_, hw_params,
                                                 &buffer_size);
    if (err < 0) {
        fprintf(stderr, "set_buffer_size failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    err = snd_pcm_hw_params(pcm_handle_, hw_params);
    if (err < 0) {
        fprintf(stderr, "hw_params failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    // Read back the values the driver actually accepted.
    snd_pcm_uframes_t neg_period = 0;
    snd_pcm_uframes_t neg_buffer = 0;
    dir = 0;
    if (snd_pcm_hw_params_get_period_size(hw_params, &neg_period, &dir) < 0) {
        fprintf(stderr, "get_period_size failed\n");
        fflush(stderr);
        return false;
    }
    dir = 0;
    if (snd_pcm_hw_params_get_buffer_size(hw_params, &neg_buffer) < 0) {
        fprintf(stderr, "get_buffer_size failed\n");
        fflush(stderr);
        return false;
    }
    period_frames_ = neg_period;
    buffer_frames_ = neg_buffer;

    // Software parameters. Start once the whole buffer is filled to avoid an
    // immediate initial underrun; wake up per period.
    snd_pcm_sw_params_t* sw_params = nullptr;
    snd_pcm_sw_params_alloca(&sw_params);
    err = snd_pcm_sw_params_current(pcm_handle_, sw_params);
    if (err < 0) {
        fprintf(stderr, "sw_params_current failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }
    snd_pcm_sw_params_set_start_threshold(pcm_handle_, sw_params, buffer_frames_);
    snd_pcm_sw_params_set_avail_min(pcm_handle_, sw_params, period_frames_);
    err = snd_pcm_sw_params(pcm_handle_, sw_params);
    if (err < 0) {
        fprintf(stderr, "sw_params failed: %s\n", snd_strerror(err));
        fflush(stderr);
        return false;
    }

    fprintf(stderr, "ok (period=%lu, buffer=%lu)\n",
            (unsigned long)period_frames_, (unsigned long)buffer_frames_);
    fflush(stderr);
    return true;
}

void AlsaAudioOutput::start() {
    if (!pcm_handle_ || started_.load()) return;

    fprintf(stderr, "[ALSA] Preparing PCM...\n");
    fflush(stderr);
    int err = snd_pcm_prepare(pcm_handle_);
    if (err < 0) {
        error_ = "ALSA: Failed to prepare PCM: " + std::string(snd_strerror(err));
        fprintf(stderr, "[ALSA] ERROR: %s\n", error_.c_str());
        fflush(stderr);
        return;
    }

    running_.store(true);
    started_.store(true);
    audio_thread_ = std::thread(&AlsaAudioOutput::runAudioThread, this);
    fprintf(stderr, "[ALSA] Audio thread started\n");
    fflush(stderr);
}

void AlsaAudioOutput::stop() noexcept {
    if (!started_.load()) return;

    running_.store(false);
    if (audio_thread_.joinable()) {
        audio_thread_.join();
    }
    started_.store(false);

    if (pcm_handle_) {
        snd_pcm_drop(pcm_handle_);
    }
}

void AlsaAudioOutput::setRenderCallback(audio::AudioRenderCallback callback,
                                       void* user) noexcept {
    render_cb_ = callback;
    render_user_ = user;
}

void AlsaAudioOutput::convertAndWrite(const float* src, uint8_t* dst,
                                     uint32_t frames) noexcept {
    const uint32_t total_samples = frames * config_.channels;

    switch (hw_format_) {
        case SND_PCM_FORMAT_FLOAT_LE: {
            std::memcpy(dst, src, total_samples * sizeof(float));
            break;
        }
        case SND_PCM_FORMAT_S32_LE: {
            auto* out = reinterpret_cast<int32_t*>(dst);
            for (uint32_t i = 0; i < total_samples; ++i) {
                float v = std::clamp(src[i], -1.0f, 1.0f);
                out[i] = static_cast<int32_t>(v * 2147483647.0f);
            }
            break;
        }
        case SND_PCM_FORMAT_S24_LE: {
            // S24_LE is a 4-byte container with the 24 valid bits in the low
            // three bytes (ALSA: "using low three bytes in 32-bit word").
            auto* out = reinterpret_cast<int32_t*>(dst);
            for (uint32_t i = 0; i < total_samples; ++i) {
                float v = std::clamp(src[i], -1.0f, 1.0f);
                out[i] = static_cast<int32_t>(v * 8388607.0f);  // 2^23 - 1
            }
            break;
        }
        case SND_PCM_FORMAT_S16_LE: {
            auto* out = reinterpret_cast<int16_t*>(dst);
            for (uint32_t i = 0; i < total_samples; ++i) {
                float v = std::clamp(src[i], -1.0f, 1.0f);
                out[i] = static_cast<int16_t>(v * 32767.0f);
            }
            break;
        }
        default: {
            std::memset(dst, 0, total_samples * hw_bytes_per_sample_);
            break;
        }
    }
}

void AlsaAudioOutput::runAudioThread() noexcept {
    fprintf(stderr, "[ALSA] Audio thread running (format=%d, hw_bps=%zu)\n",
            static_cast<int>(hw_format_), hw_bytes_per_sample_);
    fflush(stderr);

    if (!pcm_handle_ || !render_cb_) {
        fprintf(stderr, "[ALSA] ERROR: No pcm_handle or render_cb\n");
        fflush(stderr);
        return;
    }

    const uint32_t channels = config_.channels;
    const uint32_t frame_bytes =
        static_cast<uint32_t>(hw_bytes_per_sample_) * channels;
    const snd_pcm_uframes_t period_frames =
        period_frames_ != 0 ? period_frames_ : config_.buffer_frames;

    if (float_buffer_.size() < static_cast<std::size_t>(period_frames) * channels ||
        write_buffer_.size() < static_cast<std::size_t>(period_frames) * frame_bytes) {
        fprintf(stderr, "[ALSA] ERROR: scratch buffers too small\n");
        fflush(stderr);
        return;
    }

    while (running_.load(std::memory_order_relaxed)) {
        render_cb_(render_user_, float_buffer_.data(), period_frames);
        convertAndWrite(float_buffer_.data(), write_buffer_.data(),
                        static_cast<uint32_t>(period_frames));

        snd_pcm_uframes_t offset = 0;
        while (offset < period_frames && running_.load(std::memory_order_relaxed)) {
            const uint8_t* chunk =
                write_buffer_.data() + static_cast<std::size_t>(offset) * frame_bytes;
            snd_pcm_sframes_t written = snd_pcm_writei(
                pcm_handle_, chunk, period_frames - offset);
            if (written < 0) {
                // snd_pcm_writei returns a negative errno. -EPIPE (overrun)
                // and -ESTRPIPE (suspend) are recoverable.
                if (written == -EPIPE || written == -ESTRPIPE ||
                    written == -EINTR) {
                    if (xrunRecovery(static_cast<int>(written)) < 0) {
                        fprintf(stderr, "[ALSA] Fatal error, stopping audio thread\n");
                        fflush(stderr);
                        running_.store(false);
                    }
                    break;  // restart the render loop after recovery
                }
                fprintf(stderr, "[ALSA] writei failed: %s\n", snd_strerror((int)written));
                fflush(stderr);
                running_.store(false);
                break;
            }
            if (written == 0) {
                // No progress; avoid spinning forever.
                break;
            }
            offset += static_cast<snd_pcm_uframes_t>(written);
        }
    }

    fprintf(stderr, "[ALSA] Audio thread exiting\n");
    fflush(stderr);
}

int AlsaAudioOutput::xrunRecovery(int err) noexcept {
    if (!pcm_handle_) return -1;
    int rc = snd_pcm_recover(pcm_handle_, err, 1);
    if (rc < 0) {
        error_ = "ALSA: XRUN recovery failed: " + std::string(snd_strerror(rc));
        fprintf(stderr, "[ALSA] %s\n", error_.c_str());
        fflush(stderr);
    }
    return rc;
}

}  // namespace djplayer::platform
