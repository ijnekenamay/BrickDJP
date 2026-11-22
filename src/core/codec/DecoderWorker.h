#pragma once

#include "core/audio/AudioEngine.h"
#include "core/audio/AudioResampler.h"
#include "core/analysis/WaveformPyramid.h"
#include "core/analysis/BeatGrid.h"
#include "core/codec/IAudioDecoder.h"
#include "core/codec/WavDecoder.h"
#include "core/codec/Mp3Decoder.h"
#include "core/codec/FlacDecoder.h"
#include "core/concurrency/SpscQueue.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace djplayer::codec {

// Commands for the decoder worker thread
enum class DecoderCommandType : std::uint8_t {
    None = 0,
    LoadTrack,
    Seek,
    Stop,
    SetGain,
};

struct DecoderCommand {
    DecoderCommandType type{DecoderCommandType::None};
    std::int64_t timestamp_us{0};

    union {
        struct {
            char path[256];  // UTF-8 path, null-terminated
            std::uint64_t initial_frame;
        } load;
        std::uint64_t seek_frame;
        float gain_db;
    } data{};

    static DecoderCommand loadTrack(const std::string& utf8_path,
                                    std::uint64_t initial_frame = 0) noexcept {
        DecoderCommand cmd;
        cmd.type = DecoderCommandType::LoadTrack;
        std::size_t len = std::min(utf8_path.size(), sizeof(cmd.data.load.path) - 1);
        std::memcpy(cmd.data.load.path, utf8_path.c_str(), len);
        cmd.data.load.path[len] = '\0';
        cmd.data.load.initial_frame = initial_frame;
        return cmd;
    }

    static DecoderCommand seek(std::uint64_t frame) noexcept {
        DecoderCommand cmd;
        cmd.type = DecoderCommandType::Seek;
        cmd.data.seek_frame = frame;
        return cmd;
    }

    static DecoderCommand stop() noexcept {
        DecoderCommand cmd;
        cmd.type = DecoderCommandType::Stop;
        return cmd;
    }

    static DecoderCommand setGain(float gain_db) noexcept {
        DecoderCommand cmd;
        cmd.type = DecoderCommandType::SetGain;
        cmd.data.gain_db = gain_db;
        return cmd;
    }
};

// Statistics for monitoring
struct DecoderStats {
    std::atomic<std::uint64_t> frames_decoded{0};
    std::atomic<std::uint64_t> frames_written{0};
    std::atomic<std::uint64_t> underruns{0};
    std::atomic<std::uint64_t> seek_count{0};
    std::atomic<std::uint64_t> load_count{0};
    std::atomic<bool> is_active{false};
    std::atomic<bool> is_seeking{false};
};

// Background decoder worker (TECHNICAL_ARCHITECTURE §4.1, §5)
//
// Runs on a dedicated worker thread (normal priority, boosted when buffer low).
// Responsible for: file I/O, codec decode, resample to engine format, fill PCM ring buffer.
// Also generates waveform peak pyramid incrementally during decode.
// Implements head-priority decode: first N seconds decoded first for fast "ready" state.
// Must NOT be called from audio callback - it's the producer side.
class DecoderWorker {
public:
    static constexpr std::size_t kCommandQueueCapacity = 32;
    static constexpr std::size_t kDecodeChunkFrames = 4096;  // Frames per decode iteration
    // Head decode: first 4 seconds @ 48kHz stereo = 192k frames (SPEC A1: <1s to playable)
    static constexpr std::size_t kHeadDecodeFrames = 48'000 * 4;

    explicit DecoderWorker(audio::AudioEngine& engine);
    ~DecoderWorker();

    DecoderWorker(const DecoderWorker&) = delete;
    DecoderWorker& operator=(const DecoderWorker&) = delete;

    // Push a command to the worker (lock-free, from UI/input thread)
    bool enqueueCommand(const DecoderCommand& cmd) noexcept;

    // Start the worker thread
    void start();

    // Stop the worker thread (blocks until stopped)
    void stop();

    // Get statistics (lock-free)
    [[nodiscard]] const DecoderStats& stats() const noexcept { return stats_; }

    // Check if worker is currently decoding/active
    [[nodiscard]] bool isActive() const noexcept { return stats_.is_active.load(std::memory_order_relaxed); }

    // Check if head-priority decode is complete (minimum prebuffer ready)
    [[nodiscard]] bool isHeadReady() const noexcept { return head_ready_.load(std::memory_order_relaxed); }

    // Stream metadata published by the decode thread, consumed by the UI
    // thread (lock-free) and forwarded to the deck as DeckCommands.
    [[nodiscard]] std::uint64_t loadId() const noexcept {
        return load_id_.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::uint64_t trackEngineFrames() const noexcept {
        return track_engine_frames_.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::uint64_t trackBeatFrames() const noexcept {
        return track_beat_frames_.load(std::memory_order_acquire);
    }

    // Get a thread-safe copy of the waveform pyramid for UI rendering
    // Call from UI thread; blocks briefly to copy pyramid data.
    analysis::WaveformPyramid getWaveformPyramid() const;

    // Check if waveform data is available
    [[nodiscard]] bool hasWaveformData() const noexcept;

private:
    void run();
    void processCommand(const DecoderCommand& cmd);
    void handleLoadTrack(const DecoderCommand& cmd);
    void handleSeek(const DecoderCommand& cmd);
    void seekToFrame(std::uint64_t target_frame);
    void handleStop();
    void handleSetGain(float gain_db);
    void decodeLoop();
    void decodeHead();

    audio::AudioEngine& engine_;
    audio::AudioResampler resampler_;

    std::unique_ptr<IAudioDecoder> decoder_;
    concurrency::SpscQueue<DecoderCommand, kCommandQueueCapacity> command_queue_;

    std::thread worker_thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};

    std::string current_path_;
    std::uint64_t current_track_frames_{0};
    std::uint32_t current_sample_rate_{48000};
    float output_gain_linear_{0.501187f};  // -6 dB default

    // Metadata published to the UI thread (single writer: decode thread).
    std::atomic<std::uint64_t> load_id_{0};
    std::atomic<std::uint64_t> track_engine_frames_{0};
    std::atomic<std::uint64_t> track_beat_frames_{0};

    DecoderStats stats_;
    std::vector<float> decode_buffer_;
    std::vector<float> resample_buffer_;

    // Head-priority decode state
    std::atomic<bool> head_ready_{false};
    std::atomic<std::size_t> head_frames_written_{0};

    // Waveform peak pyramid (built incrementally during decode)
    mutable std::mutex pyramid_mutex_;
    analysis::WaveformPyramid waveform_pyramid_;

    // Beat grid analysis
    mutable std::mutex beat_grid_mutex_;
    std::optional<analysis::BeatGrid> beat_grid_;
    std::atomic<bool> beat_grid_ready_{false};

    // Full track PCM storage for beat analysis (cleared after analysis)
    std::vector<float> full_pcm_buffer_;
    std::size_t full_pcm_frames_{0};
    std::uint32_t full_pcm_sample_rate_{48000};
    std::uint8_t full_pcm_channels_{2};

    void analyzeBeatGrid();
    void clearFullPcmBuffer();
};

}  // namespace djplayer::codec