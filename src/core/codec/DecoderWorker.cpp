#include "core/codec/DecoderWorker.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace djplayer::codec {

DecoderWorker::DecoderWorker(audio::AudioEngine& engine)
    : engine_(engine),
      decode_buffer_(kDecodeChunkFrames * 2),   // Max stereo
      resample_buffer_(kDecodeChunkFrames * 2) {
}

DecoderWorker::~DecoderWorker() {
    stop();
}

bool DecoderWorker::enqueueCommand(const DecoderCommand& cmd) noexcept {
    return command_queue_.tryPush(cmd);
}

void DecoderWorker::start() {
    if (worker_thread_.joinable()) {
        return;
    }
    running_.store(true, std::memory_order_relaxed);
    stop_requested_.store(false, std::memory_order_relaxed);
    worker_thread_ = std::thread(&DecoderWorker::run, this);
}

void DecoderWorker::stop() {
    if (!worker_thread_.joinable()) {
        return;
    }
    stop_requested_.store(true, std::memory_order_relaxed);
    running_.store(false, std::memory_order_relaxed);
    // Push a stop command to wake up the worker
    command_queue_.tryPush(DecoderCommand::stop());
    worker_thread_.join();
}

void DecoderWorker::run() {
    // Main worker loop
    while (running_.load(std::memory_order_relaxed)) {
        // Re-align the decoder stream when the audio thread reports a playhead
        // discontinuity (seek, hot cue, beat jump, loop wrap, cue return).
        audio::AudioEngine::SeekRequest seek_request;
        while (engine_.pendingSeek(seek_request)) {
            seekToFrame(seek_request.frame);
            engine_.acknowledgeSeek(seek_request.generation);
        }

        DecoderCommand cmd;
        if (command_queue_.tryPop(cmd)) {
            processCommand(cmd);
        }

        // Decode loop - fill ring buffer when not seeking/stopping
        if (!stop_requested_.load(std::memory_order_relaxed) &&
            stats_.is_active.load(std::memory_order_relaxed) &&
            !stats_.is_seeking.load(std::memory_order_relaxed)) {
            
            // Phase 1: Head-priority decode (first 4 seconds) for fast ready state
            if (!head_ready_.load(std::memory_order_relaxed)) {
                decodeHead();
            } else {
                // Phase 2: Normal streaming decode
                decodeLoop();
            }
        } else {
            // Small sleep when idle to avoid busy-waiting
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

// Head-priority decode: decode first kHeadDecodeFrames (4 seconds @ 48kHz)
// as fast as possible to achieve "ready to play" state within 1 second (SPEC A1)
void DecoderWorker::decodeHead() {
    if (!decoder_ || !decoder_->isOpen()) {
        stats_.is_active.store(false, std::memory_order_relaxed);
        return;
    }

    // Decode until we have enough frames in ring buffer for head
    while (head_frames_written_.load(std::memory_order_relaxed) < kHeadDecodeFrames) {
        if (stop_requested_.load(std::memory_order_relaxed) ||
            !stats_.is_active.load(std::memory_order_relaxed) ||
            stats_.is_seeking.load(std::memory_order_relaxed)) {
            return;  // Interrupted
        }

        // Check ring buffer space
        std::size_t writable = engine_.ringBufferWritableFrames();
        if (writable < kDecodeChunkFrames) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        // Read frames from decoder
        std::size_t frames_read = decoder_->readFrames(decode_buffer_.data(), kDecodeChunkFrames);
        if (frames_read == 0) {
            // EOF reached before head complete (short track)
            head_ready_.store(true, std::memory_order_relaxed);
            stats_.is_active.store(false, std::memory_order_relaxed);
            return;
        }

        stats_.frames_decoded.fetch_add(frames_read, std::memory_order_relaxed);

        // Resample to engine format (48kHz stereo)
        std::size_t consumed = 0;
        std::size_t max_out = resample_buffer_.size() / 2;
        std::size_t out_frames = resampler_.process(decode_buffer_.data(), frames_read,
                                                    consumed, resample_buffer_.data(), max_out);

        if (out_frames > 0) {
            // Generate waveform peaks from resampled data (before gain)
            {
                std::lock_guard<std::mutex> lock(pyramid_mutex_);
                waveform_pyramid_.appendFrames(resample_buffer_.data(), out_frames, audio::kChannelCount);
            }

            // Apply output gain
            for (std::size_t i = 0; i < out_frames * 2; ++i) {
                resample_buffer_[i] *= output_gain_linear_;
            }

            // Write to ring buffer
            std::size_t written = engine_.writePcm(resample_buffer_.data(), out_frames);
            stats_.frames_written.fetch_add(written, std::memory_order_relaxed);
            head_frames_written_.fetch_add(written, std::memory_order_relaxed);

            if (written < out_frames) {
                stats_.underruns.fetch_add(1, std::memory_order_relaxed);
            }

            // Check if head decode is complete
            if (head_frames_written_.load(std::memory_order_relaxed) >= kHeadDecodeFrames) {
                head_ready_.store(true, std::memory_order_relaxed);
                // Don't return here - let the loop continue to normal decodeLoop()
            }
        }
    }
}

void DecoderWorker::processCommand(const DecoderCommand& cmd) {
    switch (cmd.type) {
        case DecoderCommandType::LoadTrack:
            handleLoadTrack(cmd);
            break;
        case DecoderCommandType::Seek:
            handleSeek(cmd);
            break;
        case DecoderCommandType::Stop:
            handleStop();
            break;
        case DecoderCommandType::SetGain:
            handleSetGain(cmd.data.gain_db);
            break;
        default:
            break;
    }
}

void DecoderWorker::handleLoadTrack(const DecoderCommand& cmd) {
    std::string path(cmd.data.load.path);

    // Stop any current decoding
    handleStop();

    // Select decoder based on file extension
    const auto dot_pos = path.rfind('.');
    std::string ext;
    if (dot_pos != std::string::npos) {
        ext = path.substr(dot_pos);
        // Lowercase
        for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    if (ext == ".mp3") {
        decoder_ = std::make_unique<Mp3Decoder>();
    } else if (ext == ".flac" || ext == ".fla") {
        decoder_ = std::make_unique<FlacDecoder>();
    } else {
        // Default to WAV decoder
        decoder_ = std::make_unique<WavDecoder>();
    }

    if (!decoder_->open(path)) {
        // Failed to open - notify via stats
        stats_.is_active.store(false, std::memory_order_relaxed);
        return;
    }

    // Configure resampler for source format
    const auto& info = decoder_->info();
    resampler_.configure(info.sample_rate, info.channel_count,
                         audio::kEngineSampleRate, audio::kChannelCount);

    // Publish the real track length in engine frames (48 kHz) so the deck can
    // report accurate elapsed/remaining time and stop at the true end.
    const std::uint64_t engine_frames =
        info.sample_rate > 0
            ? static_cast<std::uint64_t>(
                  (static_cast<double>(info.total_frames) *
                   static_cast<double>(audio::kEngineSampleRate)) /
                  static_cast<double>(info.sample_rate))
            : 0;
    track_engine_frames_.store(engine_frames, std::memory_order_release);
    track_beat_frames_.store(0, std::memory_order_release);
    load_id_.fetch_add(1, std::memory_order_release);

    // Clear waveform pyramid for new track
    {
        std::lock_guard<std::mutex> lock(pyramid_mutex_);
        waveform_pyramid_.clear();
    }

    // Clear beat grid for new track
    {
        std::lock_guard<std::mutex> lock(beat_grid_mutex_);
        beat_grid_.reset();
        beat_grid_ready_.store(false, std::memory_order_relaxed);
    }
    clearFullPcmBuffer();

    // Seek to initial frame if specified
    if (cmd.data.load.initial_frame > 0) {
        decoder_->seekFrame(cmd.data.load.initial_frame);
    }

    current_path_ = std::move(path);
    current_track_frames_ = info.total_frames;
    current_sample_rate_ = info.sample_rate;

    // Clear engine's PCM ring buffer for fresh track
    engine_.clearPcm();

    // Reset head-priority decode state
    head_ready_.store(false, std::memory_order_relaxed);
    head_frames_written_.store(0, std::memory_order_relaxed);

    stats_.is_active.store(true, std::memory_order_relaxed);
    stats_.load_count.fetch_add(1, std::memory_order_relaxed);
    stats_.frames_decoded.store(0, std::memory_order_relaxed);
    stats_.frames_written.store(0, std::memory_order_relaxed);
}

void DecoderWorker::handleSeek(const DecoderCommand& cmd) {
    seekToFrame(cmd.data.seek_frame);
}

void DecoderWorker::seekToFrame(std::uint64_t target_frame) {
    if (!decoder_ || !decoder_->isOpen()) {
        return;
    }

    stats_.is_seeking.store(true, std::memory_order_relaxed);

    // Seek in decoder
    if (decoder_->seekFrame(target_frame)) {
        // Clear ring buffer and reset resampler state
        engine_.clearPcm();
        resampler_.reset();
        stats_.seek_count.fetch_add(1, std::memory_order_relaxed);

        // A seek can happen during the initial head-priority decode. Treat the
        // head as ready so the normal streaming path resumes from the target.
        head_frames_written_.store(kHeadDecodeFrames, std::memory_order_relaxed);
        head_ready_.store(true, std::memory_order_relaxed);
    }

    stats_.is_seeking.store(false, std::memory_order_relaxed);
}

void DecoderWorker::handleStop() {
    if (decoder_ && decoder_->isOpen()) {
        decoder_->close();
    }
    decoder_.reset();
    stats_.is_active.store(false, std::memory_order_relaxed);
    stats_.is_seeking.store(false, std::memory_order_relaxed);
    engine_.clearPcm();
    resampler_.reset();
    clearFullPcmBuffer();
}

void DecoderWorker::handleSetGain(float gain_db) {
    const float clamped_db = std::clamp(gain_db, -12.0f, 0.0f);
    output_gain_linear_ = std::pow(10.0f, clamped_db / 20.0f);
}

void DecoderWorker::decodeLoop() {
    if (!decoder_ || !decoder_->isOpen()) {
        stats_.is_active.store(false, std::memory_order_relaxed);
        return;
    }

    // Check if we have enough space in ring buffer
    std::size_t writable = engine_.ringBufferWritableFrames();
    if (writable < kDecodeChunkFrames) {
        // Buffer is getting full, yield briefly
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return;
    }

    // Read frames from decoder
    std::size_t frames_read = decoder_->readFrames(decode_buffer_.data(), kDecodeChunkFrames);
    if (frames_read == 0) {
        // EOF reached - analyze beat grid
        analyzeBeatGrid();
        stats_.is_active.store(false, std::memory_order_relaxed);
        return;
    }

    stats_.frames_decoded.fetch_add(frames_read, std::memory_order_relaxed);

    // Resample to engine format (48kHz stereo)
    std::size_t consumed = 0;
    std::size_t max_out = resample_buffer_.size() / 2;
    std::size_t out_frames = resampler_.process(decode_buffer_.data(), frames_read,
                                                consumed, resample_buffer_.data(), max_out);

    if (out_frames > 0) {
        // Accumulate full PCM for beat analysis (before gain, after resample)
        if (full_pcm_buffer_.capacity() < full_pcm_frames_ + out_frames) {
            full_pcm_buffer_.reserve(full_pcm_frames_ + out_frames + kDecodeChunkFrames * 2);
        }
        full_pcm_buffer_.insert(full_pcm_buffer_.end(),
                                resample_buffer_.data(),
                                resample_buffer_.data() + out_frames * 2);
        full_pcm_frames_ += out_frames;
        full_pcm_sample_rate_ = audio::kEngineSampleRate;
        full_pcm_channels_ = audio::kChannelCount;

        // Generate waveform peaks from resampled data (before gain)
        {
            std::lock_guard<std::mutex> lock(pyramid_mutex_);
            waveform_pyramid_.appendFrames(resample_buffer_.data(), out_frames, audio::kChannelCount);
        }

        // Apply output gain
        for (std::size_t i = 0; i < out_frames * 2; ++i) {
            resample_buffer_[i] *= output_gain_linear_;
        }

        // Write to ring buffer
        std::size_t written = engine_.writePcm(resample_buffer_.data(), out_frames);
        stats_.frames_written.fetch_add(written, std::memory_order_relaxed);

        if (written < out_frames) {
            stats_.underruns.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

void DecoderWorker::analyzeBeatGrid() {
    if (full_pcm_frames_ == 0) {
        return;
    }

    analysis::SimpleBeatGridAnalyzer analyzer;
    auto grid = analyzer.analyze(
        full_pcm_buffer_.data(),
        full_pcm_frames_,
        full_pcm_sample_rate_,
        full_pcm_channels_
    );

    if (grid) {
        std::lock_guard<std::mutex> lock(beat_grid_mutex_);
        beat_grid_ = std::move(grid);
        beat_grid_ready_.store(true, std::memory_order_relaxed);

        // Set beat frames for quantization (published to the UI thread, which
        // forwards it to the deck as a DeckCommand; the decode thread must not
        // touch the deck controller directly).
        if (beat_grid_->valid && beat_grid_->bpm > 0.0) {
            const std::uint64_t beat_frames =
                beat_grid_->framesPerBeat(full_pcm_sample_rate_);
            track_beat_frames_.store(beat_frames, std::memory_order_release);
        }
    }

    // Clear full PCM buffer after analysis to save memory
    clearFullPcmBuffer();
}

void DecoderWorker::clearFullPcmBuffer() {
    full_pcm_buffer_.clear();
    full_pcm_buffer_.shrink_to_fit();
    full_pcm_frames_ = 0;
}

// Thread-safe access to waveform pyramid for UI
analysis::WaveformPyramid DecoderWorker::getWaveformPyramid() const {
    std::lock_guard<std::mutex> lock(pyramid_mutex_);
    return waveform_pyramid_;  // Copy (WaveformPyramid is movable)
}

bool DecoderWorker::hasWaveformData() const noexcept {
    std::lock_guard<std::mutex> lock(pyramid_mutex_);
    return !waveform_pyramid_.empty();
}

}  // namespace djplayer::codec