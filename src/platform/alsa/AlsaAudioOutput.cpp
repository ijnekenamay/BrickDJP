#include "platform/alsa/AlsaAudioOutput.h"

#include <algorithm>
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

    // Open PCM device
    int err = snd_pcm_open(&pcm_handle_, config_.device.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) {
        error_ = "ALSA: Failed to open PCM device: " + std::string(snd_strerror(err));
        return false;
    }

    if (!configurePcm()) {
        return false;
    }

    // Get actual buffer size
    snd_pcm_uframes_t buffer_size;
    snd_pcm_get_params(pcm_handle_, &buffer_size, nullptr);

    info_.name = "alsa:" + config_.device;
    info_.sample_rate = config_.sample_rate;
    info_.channel_count = config_.channels;
    info_.valid_bits = 32;
    info_.buffer_frames = static_cast<uint32_t>(buffer_size);
    info_.is_float = true;

    // Allocate write buffer for non-mmap mode
    write_buffer_.resize(config_.buffer_frames * config_.channels * sizeof(float));

    return true;
}

bool AlsaAudioOutput::configurePcm() noexcept {
    snd_pcm_hw_params_t* hw_params;
    snd_pcm_hw_params_alloca(&hw_params);

    int err = snd_pcm_hw_params_any(pcm_handle_, hw_params);
    if (err < 0) {
        error_ = "ALSA: Failed to initialize hw params: " + std::string(snd_strerror(err));
        return false;
    }

    // Set access mode
    if (config_.mmap_mode) {
        err = snd_pcm_hw_params_set_access(pcm_handle_, hw_params, SND_PCM_ACCESS_MMAP_INTERLEAVED);
    } else {
        err = snd_pcm_hw_params_set_access(pcm_handle_, hw_params, SND_PCM_ACCESS_RW_INTERLEAVED);
    }
    if (err < 0) {
        error_ = "ALSA: Failed to set access mode: " + std::string(snd_strerror(err));
        return false;
    }

    // Set format (float32)
    err = snd_pcm_hw_params_set_format(pcm_handle_, hw_params, SND_PCM_FORMAT_FLOAT_LE);
    if (err < 0) {
        error_ = "ALSA: Failed to set format: " + std::string(snd_strerror(err));
        return false;
    }

    // Set channels
    err = snd_pcm_hw_params_set_channels(pcm_handle_, hw_params, config_.channels);
    if (err < 0) {
        error_ = "ALSA: Failed to set channels: " + std::string(snd_strerror(err));
        return false;
    }

    // Set sample rate
    unsigned int rate = config_.sample_rate;
    err = snd_pcm_hw_params_set_rate_near(pcm_handle_, hw_params, &rate, nullptr);
    if (err < 0 || rate != config_.sample_rate) {
        error_ = "ALSA: Failed to set sample rate: " + std::string(snd_strerror(err));
        return false;
    }

    // Set buffer size (periods * period_size)
    snd_pcm_uframes_t period_size = config_.buffer_frames;
    err = snd_pcm_hw_params_set_period_size_near(pcm_handle_, hw_params, &period_size, nullptr);
    if (err < 0) {
        error_ = "ALSA: Failed to set period size: " + std::string(snd_strerror(err));
        return false;
    }
    config_.buffer_frames = static_cast<uint32_t>(period_size);

    snd_pcm_uframes_t buffer_size = period_size * config_.periods;
    err = snd_pcm_hw_params_set_buffer_size_near(pcm_handle_, hw_params, &buffer_size);
    if (err < 0) {
        error_ = "ALSA: Failed to set buffer size: " + std::string(snd_strerror(err));
        return false;
    }

    // Apply params
    err = snd_pcm_hw_params(pcm_handle_, hw_params);
    if (err < 0) {
        error_ = "ALSA: Failed to apply hw params: " + std::string(snd_strerror(err));
        return false;
    }

    // Set software params for start threshold
    snd_pcm_sw_params_t* sw_params;
    snd_pcm_sw_params_alloca(&sw_params);
    snd_pcm_sw_params_current(pcm_handle_, sw_params);
    snd_pcm_sw_params_set_start_threshold(pcm_handle_, sw_params, period_size);
    snd_pcm_sw_params_set_avail_min(pcm_handle_, sw_params, period_size);
    err = snd_pcm_sw_params(pcm_handle_, sw_params);
    if (err < 0) {
        error_ = "ALSA: Failed to set sw params: " + std::string(snd_strerror(err));
        return false;
    }

    return true;
}

void AlsaAudioOutput::start() {
    if (!pcm_handle_ || started_.load()) return;

    // Prepare PCM
    int err = snd_pcm_prepare(pcm_handle_);
    if (err < 0) {
        error_ = "ALSA: Failed to prepare PCM: " + std::string(snd_strerror(err));
        return;
    }

    running_.store(true);
    started_.store(true);
    audio_thread_ = std::thread(&AlsaAudioOutput::runAudioThread, this);
}

void AlsaAudioOutput::stop() noexcept {
    if (!started_.load()) return;

    running_.store(false);
    if (audio_thread_.joinable()) {
        audio_thread_.join();
    }
    started_.store(false);

    if (pcm_handle_) {
        snd_pcm_drain(pcm_handle_);
    }
}

void AlsaAudioOutput::setRenderCallback(audio::AudioRenderCallback callback, void* user) noexcept {
    render_cb_ = callback;
    render_user_ = user;
}

void AlsaAudioOutput::runAudioThread() noexcept {
    if (!pcm_handle_ || !render_cb_) return;

    const uint32_t frames_per_period = config_.buffer_frames;
    const uint32_t channels = config_.channels;
    const size_t bytes_per_frame = channels * sizeof(float);

    if (config_.mmap_mode) {
        // MMAP mode - write directly to hardware buffer
        while (running_.load()) {
            snd_pcm_uframes_t avail = snd_pcm_avail_update(pcm_handle_);
            if (avail < 0) {
                if (avail == -EPIPE) {
                    xrunRecovery();
                    continue;
                }
                break;
            }

            if (avail < frames_per_period) {
                // Wait for more space
                int err = snd_pcm_wait(pcm_handle_, 10);
                if (err < 0) continue;
                continue;
            }

            // Get mmap area
            const snd_pcm_channel_area_t* areas = nullptr;
            snd_pcm_uframes_t offset;
            snd_pcm_uframes_t frames = frames_per_period;

            int err = snd_pcm_mmap_begin(pcm_handle_, &areas, &offset, &frames);
            if (err < 0) {
                if (err == -EPIPE) {
                    xrunRecovery();
                    continue;
                }
                break;
            }

            if (frames < frames_per_period) {
                frames = frames_per_period;
            }

            // Render directly to mmap buffer
            float* dst = reinterpret_cast<float*>(reinterpret_cast<char*>(areas[0].addr) + offset * bytes_per_frame);
            render_cb_(render_user_, dst, frames);

            // Commit
            err = snd_pcm_mmap_commit(pcm_handle_, offset, frames);
            if (err < 0) {
                if (err == -EPIPE) {
                    xrunRecovery();
                    continue;
                }
                break;
            }
        }
    } else {
        // RW mode - use intermediate buffer
        while (running_.load()) {
            snd_pcm_uframes_t avail = snd_pcm_avail_update(pcm_handle_);
            if (avail < 0) {
                if (avail == -EPIPE) {
                    xrunRecovery();
                    continue;
                }
                break;
            }

            if (avail < frames_per_period) {
                int err = snd_pcm_wait(pcm_handle_, 10);
                if (err < 0) continue;
                continue;
            }

            // Render to local buffer
            float* dst = reinterpret_cast<float*>(write_buffer_.data());
            render_cb_(render_user_, dst, frames_per_period);

            // Write to ALSA
            snd_pcm_sframes_t written = snd_pcm_writei(pcm_handle_, write_buffer_.data(), frames_per_period);
            if (written < 0) {
                if (written == -EPIPE) {
                    xrunRecovery();
                    continue;
                }
                break;
            }
        }
    }
}

void AlsaAudioOutput::xrunRecovery() noexcept {
    if (!pcm_handle_) return;

    int err = snd_pcm_prepare(pcm_handle_);
    if (err < 0) {
        error_ = "ALSA: XRUN recovery failed: " + std::string(snd_strerror(err));
    }
}

}  // namespace djplayer::platform