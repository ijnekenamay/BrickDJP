#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <optional>
#include <string>
#include <cmath>

namespace djplayer::analysis {

// Beat grid analysis results (SPEC §7.2, §7.4, §7.5)
// Provides BPM, beat positions, and key for quantization

struct BeatGrid {
    double bpm{120.0};                    // Detected BPM
    std::uint8_t key{0};                  // Detected key (0-11, C=0)
    bool key_is_minor{false};             // Major/minor
    std::vector<double> beat_positions_sec;  // Beat positions in seconds
    double first_beat_sec{0.0};           // First beat position (offset)
    double confidence{0.0};               // Detection confidence 0.0-1.0
    bool valid{false};                    // True if analysis succeeded

    // Get frames per beat at given sample rate
    [[nodiscard]] std::uint64_t framesPerBeat(std::uint32_t sample_rate) const noexcept {
        if (bpm <= 0.0) return 0;
        return static_cast<std::uint64_t>(std::round(60.0 * sample_rate / bpm));
    }

    // Quantize frame to nearest beat
    [[nodiscard]] std::uint64_t quantizeFrame(std::uint64_t frame, std::uint32_t sample_rate) const noexcept {
        const std::uint64_t beat_frames = framesPerBeat(sample_rate);
        if (beat_frames == 0) return frame;
        const double frame_sec = static_cast<double>(frame) / sample_rate;
        const double beat_sec = 60.0 / bpm;
        const double quantized_sec = std::round((frame_sec - first_beat_sec) / beat_sec) * beat_sec + first_beat_sec;
        return static_cast<std::uint64_t>(std::round(quantized_sec * sample_rate));
    }
};

// Beat grid analyzer interface
// Implementations can use different algorithms (librosa, aubio, custom)
class BeatGridAnalyzer {
public:
    virtual ~BeatGridAnalyzer() = default;

    // Analyze audio file and return beat grid
    // pcm: interleaved float samples at sample_rate
    // frames: total frames in pcm
    // channels: 1 (mono) or 2 (stereo)
    // Returns empty optional on failure
    virtual std::optional<BeatGrid> analyze(
        const float* pcm,
        std::size_t frames,
        std::uint32_t sample_rate,
        std::uint8_t channels
    ) const noexcept = 0;

    // Analyze from file (decodes internally)
    virtual std::optional<BeatGrid> analyzeFile(const std::string& path) const noexcept = 0;
};

// Simple onset-based beat detector (no external dependencies)
// Uses spectral flux onset detection + tempo estimation via autocorrelation
class SimpleBeatGridAnalyzer : public BeatGridAnalyzer {
public:
    SimpleBeatGridAnalyzer() = default;
    ~SimpleBeatGridAnalyzer() = default;

    std::optional<BeatGrid> analyze(
        const float* pcm,
        std::size_t frames,
        std::uint32_t sample_rate,
        std::uint8_t channels
    ) const noexcept override;

    std::optional<BeatGrid> analyzeFile(const std::string& path) const noexcept override;

private:
    static constexpr std::size_t kFrameSize = 2048;
    static constexpr std::size_t kHopSize = 512;
    static constexpr double kMinBPM = 60.0;
    static constexpr double kMaxBPM = 200.0;

    // Compute spectral flux onset detection function
    std::vector<float> computeOnsetFunction(
        const float* pcm,
        std::size_t frames,
        std::uint32_t sample_rate,
        std::uint8_t channels
    ) const noexcept;

    // Estimate tempo from onset function using autocorrelation
    double estimateTempo(const std::vector<float>& onset_function, std::uint32_t sample_rate) const noexcept;

    // Find beat positions from onset function and tempo
    std::vector<double> findBeats(
        const std::vector<float>& onset_function,
        double tempo_bpm,
        std::uint32_t sample_rate
    ) const noexcept;

    // Simple key detection (Krumhansl-Schmuckler)
    std::pair<std::uint8_t, bool> detectKey(
        const float* pcm,
        std::size_t frames,
        std::uint32_t sample_rate,
        std::uint8_t channels
    ) const noexcept;
};

}  // namespace djplayer::analysis