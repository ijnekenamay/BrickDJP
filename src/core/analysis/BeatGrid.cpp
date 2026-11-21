#include "core/analysis/BeatGrid.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>
#include <string>
#include <fstream>
#include <cstring>

namespace djplayer::analysis {

// Hann window
static std::vector<float> makeHannWindow(std::size_t size) {
    std::vector<float> window(size);
    for (std::size_t i = 0; i < size; ++i) {
        window[i] = 0.5f * (1.0f - std::cos(2.0f * M_PI * i / (size - 1)));
    }
    return window;
}

// Simple FFT using Cooley-Tukey (for onset detection)
static void fft(std::vector<std::complex<float>>& x) noexcept {
    const std::size_t N = x.size();
    if (N <= 1) return;

    // Bit-reverse permutation
    for (std::size_t i = 1, j = 0; i < N; ++i) {
        std::size_t bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }

    // Cooley-Tukey
    for (std::size_t len = 2; len <= N; len <<= 1) {
        const float angle = -2.0f * M_PI / len;
        std::complex<float> wlen(std::cos(angle), std::sin(angle));
        for (std::size_t i = 0; i < N; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (std::size_t j = 0; j < len / 2; ++j) {
                std::complex<float> u = x[i + j];
                std::complex<float> v = x[i + j + len / 2] * w;
                x[i + j] = u + v;
                x[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

// Magnitude spectrum
static std::vector<float> magnitudeSpectrum(const std::vector<std::complex<float>>& x) {
    std::vector<float> mag(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        mag[i] = std::abs(x[i]);
    }
    return mag;
}

std::vector<float> SimpleBeatGridAnalyzer::computeOnsetFunction(
    const float* pcm,
    std::size_t frames,
    std::uint32_t /*sample_rate*/,
    std::uint8_t channels
) const noexcept {
    const std::size_t frame_size = kFrameSize;
    const std::size_t hop_size = kHopSize;
    const std::size_t num_frames = (frames + hop_size - 1) / hop_size;

    std::vector<float> window = makeHannWindow(frame_size);
    std::vector<float> prev_mag(frame_size / 2, 0.0f);
    std::vector<float> onset_function;
    onset_function.reserve(num_frames);

    std::vector<std::complex<float>> fft_buffer(frame_size);

    for (std::size_t frame_idx = 0; frame_idx < num_frames; ++frame_idx) {
        const std::size_t start = frame_idx * hop_size;
        const std::size_t end = std::min(start + frame_size, frames);
        const std::size_t valid = end - start;

        // Fill FFT buffer (mono mix if stereo)
        for (std::size_t i = 0; i < frame_size; ++i) {
            if (i < valid) {
                float sample = 0.0f;
                if (channels == 1) {
                    sample = pcm[start + i];
                } else {
                    sample = (pcm[(start + i) * 2] + pcm[(start + i) * 2 + 1]) * 0.5f;
                }
                fft_buffer[i] = std::complex<float>(sample * window[i], 0.0f);
            } else {
                fft_buffer[i] = std::complex<float>(0.0f, 0.0f);
            }
        }

        // FFT
        fft(fft_buffer);
        std::vector<float> mag = magnitudeSpectrum(fft_buffer);

        // Keep only positive frequencies (half)
        mag.resize(frame_size / 2);

        // Spectral flux: sum of positive differences
        float flux = 0.0f;
        for (std::size_t i = 0; i < frame_size / 2; ++i) {
            float diff = mag[i] - prev_mag[i];
            if (diff > 0.0f) flux += diff;
        }
        onset_function.push_back(flux);
        prev_mag = mag;
    }

    // Smooth onset function with moving average
    const std::size_t smooth_window = 3;
    std::vector<float> smoothed(onset_function.size(), 0.0f);
    for (std::size_t i = 0; i < onset_function.size(); ++i) {
        float sum = 0.0f;
        int count = 0;
        for (std::size_t j = 0; j < smooth_window && i + j < onset_function.size(); ++j) {
            sum += onset_function[i + j];
            count++;
        }
        smoothed[i] = sum / count;
    }

    return smoothed;
}

double SimpleBeatGridAnalyzer::estimateTempo(
    const std::vector<float>& onset_function,
    std::uint32_t sample_rate
) const noexcept {
    if (onset_function.size() < 2) return 120.0;

    // Autocorrelation of onset function
    const std::size_t max_lag = static_cast<std::size_t>(sample_rate * 60.0 / kMinBPM / (kHopSize / static_cast<float>(sample_rate)));  // ~2 seconds in frames
    const std::size_t min_lag = static_cast<std::size_t>(sample_rate * 60.0 / kMaxBPM / (kHopSize / static_cast<float>(sample_rate)));
    const std::size_t n = onset_function.size();

    std::vector<float> autocorr(max_lag, 0.0f);

    for (std::size_t lag = min_lag; lag < max_lag && lag < n; ++lag) {
        float sum = 0.0f;
        int count = 0;
        for (std::size_t i = 0; i + lag < n; ++i) {
            sum += onset_function[i] * onset_function[i + lag];
            count++;
        }
        if (count > 0) autocorr[lag] = sum / count;
    }

    // Find peak in autocorrelation
    std::size_t best_lag = min_lag;
    float best_val = 0.0f;
    for (std::size_t lag = min_lag; lag < max_lag && lag < autocorr.size(); ++lag) {
        if (autocorr[lag] > best_val) {
            best_val = autocorr[lag];
            best_lag = lag;
        }
    }

    // Convert lag to BPM
    const double hop_sec = static_cast<double>(kHopSize) / sample_rate;
    const double period_sec = best_lag * hop_sec;
    double bpm = 60.0 / period_sec;

    // Clamp to valid range
    bpm = std::clamp(bpm, kMinBPM, kMaxBPM);

    return bpm;
}

std::vector<double> SimpleBeatGridAnalyzer::findBeats(
    const std::vector<float>& onset_function,
    double tempo_bpm,
    std::uint32_t sample_rate
) const noexcept {
    const double beat_sec = 60.0 / tempo_bpm;
    const double hop_sec = static_cast<double>(kHopSize) / sample_rate;

    std::vector<double> beats;
    if (onset_function.empty()) return beats;

    // Find first strong onset as anchor
    float max_onset = 0.0f;
    std::size_t first_peak = 0;
    for (std::size_t i = 0; i < std::min<std::size_t>(onset_function.size(), 100); ++i) {
        if (onset_function[i] > max_onset) {
            max_onset = onset_function[i];
            first_peak = i;
        }
    }

    // Generate beat grid from first peak
    double first_beat_sec = first_peak * hop_sec;
    double current_beat = first_beat_sec;

    // Refine by finding nearest onset to each predicted beat
    while (current_beat < onset_function.size() * hop_sec) {
        // Find onset frame nearest to predicted beat
        std::size_t predicted_frame = static_cast<std::size_t>(current_beat / hop_sec);
        std::size_t search_start = (predicted_frame > 10) ? predicted_frame - 10 : 0;
        std::size_t search_end = std::min(predicted_frame + 10, onset_function.size());

        float best_onset = 0.0f;
        std::size_t best_frame = predicted_frame;
        for (std::size_t i = search_start; i < search_end; ++i) {
            if (onset_function[i] > best_onset) {
                best_onset = onset_function[i];
                best_frame = i;
            }
        }

        beats.push_back(best_frame * hop_sec);
        current_beat += beat_sec;
    }

    return beats;
}

std::pair<std::uint8_t, bool> SimpleBeatGridAnalyzer::detectKey(
    const float* pcm,
    std::size_t frames,
    std::uint32_t sample_rate,
    std::uint8_t channels
) const noexcept {
    // Krumhansl-Schmuckler key profiles (major/minor)
    static constexpr float kMajorProfile[12] = {
        6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f
    };
    static constexpr float kMinorProfile[12] = {
        6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f
    };

    // Compute chroma (pitch class) features
    float chroma[12] = {0};
    const std::size_t frame_size = 8192;
    const std::size_t hop_size = 4096;

    std::vector<float> window = makeHannWindow(frame_size);
    std::vector<std::complex<float>> fft_buffer(frame_size);

    for (std::size_t start = 0; start + frame_size <= frames; start += hop_size) {
        // Fill FFT buffer
        for (std::size_t i = 0; i < frame_size; ++i) {
            float sample = 0.0f;
            if (channels == 1) {
                sample = pcm[start + i];
            } else {
                sample = (pcm[(start + i) * 2] + pcm[(start + i) * 2 + 1]) * 0.5f;
            }
            fft_buffer[i] = std::complex<float>(sample * window[i], 0.0f);
        }

        fft(fft_buffer);

        // Map FFT bins to chroma
        for (std::size_t i = 1; i < frame_size / 2; ++i) {
            double freq = i * sample_rate / static_cast<double>(frame_size);
            if (freq < 80.0 || freq > 2000.0) continue;  // Musical range

            // Convert frequency to MIDI note
            double midi = 69.0 + 12.0 * std::log2(freq / 440.0);
            int note = static_cast<int>(std::round(midi));
            int pitch_class = ((note % 12) + 12) % 12;

            float mag = std::abs(fft_buffer[i]);
            chroma[pitch_class] += mag;
        }
    }

    // Normalize chroma
    float sum = 0.0f;
    for (int i = 0; i < 12; ++i) sum += chroma[i];
    if (sum > 0.0f) {
        for (int i = 0; i < 12; ++i) chroma[i] /= sum;
    }

    // Correlate with key profiles
    float best_corr = -1.0f;
    int best_key = 0;
    bool best_minor = false;

    for (int tonic = 0; tonic < 12; ++tonic) {
        // Major
        float corr_major = 0.0f;
        for (int i = 0; i < 12; ++i) {
            int pc = (tonic + i) % 12;
            corr_major += chroma[pc] * kMajorProfile[i];
        }
        if (corr_major > best_corr) {
            best_corr = corr_major;
            best_key = tonic;
            best_minor = false;
        }

        // Minor
        float corr_minor = 0.0f;
        for (int i = 0; i < 12; ++i) {
            int pc = (tonic + i) % 12;
            corr_minor += chroma[pc] * kMinorProfile[i];
        }
        if (corr_minor > best_corr) {
            best_corr = corr_minor;
            best_key = tonic;
            best_minor = true;
        }
    }

    return {static_cast<std::uint8_t>(best_key), best_minor};
}

std::optional<BeatGrid> SimpleBeatGridAnalyzer::analyze(
    const float* pcm,
    std::size_t frames,
    std::uint32_t sample_rate,
    std::uint8_t channels
) const noexcept {
    if (!pcm || frames == 0 || sample_rate == 0 || channels == 0) {
        return std::nullopt;
    }

    BeatGrid grid;

    // Downsample to mono for analysis if stereo
    // (Already handled in computeOnsetFunction)

    // 1. Compute onset function
    std::vector<float> onset_function = computeOnsetFunction(pcm, frames, sample_rate, channels);
    if (onset_function.empty()) {
        return std::nullopt;
    }

    // 2. Estimate tempo
    double bpm = estimateTempo(onset_function, sample_rate);
    grid.bpm = bpm;

    // 3. Find beat positions
    grid.beat_positions_sec = findBeats(onset_function, bpm, sample_rate);
    if (!grid.beat_positions_sec.empty()) {
        grid.first_beat_sec = grid.beat_positions_sec[0];
    }

    // 4. Detect key
    auto [key, is_minor] = detectKey(pcm, frames, sample_rate, channels);
    grid.key = key;
    grid.key_is_minor = is_minor;

    // 5. Compute confidence (based on onset clarity and tempo stability)
    float onset_sum = 0.0f;
    for (float v : onset_function) onset_sum += v;
    float onset_mean = onset_sum / onset_function.size();
    grid.confidence = std::min(1.0f, onset_mean * 10.0f);  // Heuristic

    grid.valid = true;
    return grid;
}

std::optional<BeatGrid> SimpleBeatGridAnalyzer::analyzeFile(const std::string& path) const noexcept {
    // This would decode the file first
    // For now, return empty - the decoder worker will call analyze() with decoded PCM
    (void)path;
    return std::nullopt;
}

}  // namespace djplayer::analysis