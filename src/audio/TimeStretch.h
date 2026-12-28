#pragma once

#include "signalsmith-stretch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace brickdjp {

// Streaming wrapper around Signalsmith Stretch (spectral time-stretch).
// Input and output are interleaved stereo float. The first output frame
// aligns with the first input frame: the engine's pre-roll is discarded
// internally, so callers only need contextFrames() of audio before a
// seek target for full quality at the target itself.
class TimeStretcher {
public:
    // 4096/1024 at 48 kHz: shorter than the library default
    // (5760/1440) so kick/clap transients stay tight, with split
    // computation to spread the spectral work across intervals.
    explicit TimeStretcher(int blockFrames = kBlockFrames,
                           int intervalFrames = kIntervalFrames) {
        stretcher_.configure(2, blockFrames, intervalFrames, true);
        clear();
    }

    void clear() {
        stretcher_.reset();
        input_[0].clear();
        input_[1].clear();
        output_.clear();
        outputHead_ = 0;
        primed_ = false;
        flushed_ = false;
        totalInput_ = 0;
        processInput_ = 0;
        totalRawOutput_ = 0;
        prerollTotal_ = static_cast<std::size_t>(stretcher_.outputLatency());
        prerollRemaining_ = prerollTotal_;
        receivedFrames_ = 0;
        history_.clear();
        historyStart_ = 0;
        grains_.clear();
        hpState_ = 0.0f;
        fastEnv_ = 0.0f;
        slowEnv_ = 0.0f;
        lastOnset_ = -100000;
    }

    void setTempo(double tempo) {
        tempo_ = std::clamp(tempo, 0.01, 4.0);
    }

    // Pitch shift independent of tempo (Phase 5 key shift foundation).
    // Formant compensation keeps vocal character from shifting with
    // the pitch. Not wired to the UI yet.
    void setPitchSemitones(double semitones) {
        pitchSemitones_ = std::clamp(semitones, -12.0, 12.0);
        stretcher_.setTransposeSemitones(
            static_cast<float>(pitchSemitones_));
        stretcher_.setFormantFactor(1.0f, pitchSemitones_ != 0.0);
    }
    double pitchSemitones() const { return pitchSemitones_; }

    void setTransientLayerEnabled(bool enabled) {
        transientLayerEnabled_ = enabled;
    }

    // Source frames of context to decode before a seek target.
    std::size_t contextFrames() const {
        return static_cast<std::size_t>(stretcher_.seekLength());
    }

    void putSamples(const float* interleaved, std::size_t frames) {
        if (flushed_ || frames == 0) return;
        if (transientLayerEnabled_) detectTransients(interleaved, frames);
        for (std::size_t i = 0; i < frames; ++i) {
            input_[0].push_back(interleaved[i * 2]);
            input_[1].push_back(interleaved[i * 2 + 1]);
        }
        totalInput_ += frames;
        processAvailable(false);
    }

    std::size_t numSamples() const {
        return (output_.size() - outputHead_) / 2;
    }

    std::size_t receiveSamples(float* interleaved, std::size_t frames) {
        const std::size_t count = std::min(frames, numSamples());
        if (count > 0) {
            std::memcpy(interleaved, output_.data() + outputHead_,
                        count * 2 * sizeof(float));
            applyTransientGrains(interleaved, count);
            receivedFrames_ += count;
            outputHead_ += count * 2;
            if (outputHead_ == output_.size()) {
                output_.clear();
                outputHead_ = 0;
            } else if (outputHead_ > 65536) {
                output_.erase(output_.begin(),
                              output_.begin() + static_cast<std::ptrdiff_t>(outputHead_));
                outputHead_ = 0;
            }
        }
        return count;
    }

    void flush() {
        if (flushed_) return;
        flushed_ = true;
        processAvailable(true);
    }

private:
    static constexpr int kBlockFrames = 4096;
    static constexpr int kIntervalFrames = 1024;

    struct ChannelPointers {
        float* channel[2];
        float* operator[](int index) { return channel[index]; }
    };

    void appendRawOutput(const std::array<std::vector<float>, 2>& planar,
                         std::size_t frames) {
        for (std::size_t i = 0; i < frames; ++i) {
            if (prerollRemaining_ > 0) {
                --prerollRemaining_;
                continue;
            }
            output_.push_back(planar[0][i]);
            output_.push_back(planar[1][i]);
        }
        totalRawOutput_ += frames;
    }

    // Phase 3 transient layer: spectral stretching smears attacks
    // over the block window. Detect onsets (high-frequency energy
    // flux, stereo-linked) on the input and overlay a short
    // time-domain grain of the original attack at the mapped output
    // position, restoring click/kick definition. Sustained material
    // stays purely on the spectral path.
    struct Grain {
        uint64_t outputStart = 0;
        std::vector<float> samples;  // interleaved, kGrainFrames
    };
    static constexpr std::size_t kGrainFrames = 1440;  // 30 ms
    static constexpr std::size_t kGrainPreFrames = 96; // 2 ms

    void detectTransients(const float* interleaved, std::size_t frames) {
        for (std::size_t i = 0; i < frames; ++i) {
            history_.push_back(interleaved[i * 2]);
            history_.push_back(interleaved[i * 2 + 1]);
        }
        for (std::size_t i = 0; i < frames; ++i) {
            const uint64_t frame = totalInput_ + i;
            const float mono = 0.5f * (interleaved[i * 2] +
                                       interleaved[i * 2 + 1]);
            const float hp = mono - hpState_;
            hpState_ += 0.35f * (mono - hpState_);
            const float energy = hp * hp + 0.25f * mono * mono;
            fastEnv_ += 0.25f * (energy - fastEnv_);
            slowEnv_ += 0.002f * (energy - slowEnv_);
            if (fastEnv_ > 0.001f && fastEnv_ > 4.0f * slowEnv_ &&
                static_cast<int64_t>(frame) - lastOnset_ > 2400) {
                lastOnset_ = static_cast<int64_t>(frame);
                Grain grain;
                const uint64_t inputStart =
                    frame > kGrainPreFrames ? frame - kGrainPreFrames : 0;
                grain.outputStart = static_cast<uint64_t>(
                    static_cast<double>(inputStart) / tempo_);
                grain.samples.assign(kGrainFrames * 2, 0.0f);
                grains_.push_back(std::move(grain));
                pendingGrainInputStart_.push_back(inputStart);
            }
        }
        // Fill grains whose input window is now fully in history.
        const uint64_t historyEnd = totalInput_ + frames;
        for (std::size_t g = 0; g < grains_.size(); ++g) {
            if (grains_[g].samples.empty()) continue;
            const uint64_t start = pendingGrainInputStart_[g];
            if (start + kGrainFrames > historyEnd) continue;
            for (std::size_t i = 0; i < kGrainFrames; ++i) {
                const uint64_t index = start + i;
                if (index < historyStart_) continue;
                const std::size_t offset =
                    static_cast<std::size_t>(index - historyStart_) * 2;
                if (offset + 1 >= history_.size()) break;
                const float fadeIn = i < kGrainPreFrames
                    ? static_cast<float>(i) / kGrainPreFrames : 1.0f;
                const float decay = std::exp(
                    -3.0f * static_cast<float>(i) / kGrainFrames);
                const float gain = 0.55f * fadeIn * decay;
                grains_[g].samples[i * 2] = history_[offset] * gain;
                grains_[g].samples[i * 2 + 1] = history_[offset + 1] * gain;
            }
            pendingGrainInputStart_[g] = UINT64_MAX;
        }
        // Trim history to the last ~170 ms.
        if (history_.size() > 16384) {
            const std::size_t drop = history_.size() - 8192;
            history_.erase(history_.begin(),
                           history_.begin() + static_cast<std::ptrdiff_t>(drop));
            historyStart_ += drop / 2;
        }
    }

    void applyTransientGrains(float* interleaved, std::size_t frames) {
        for (std::size_t g = 0; g < grains_.size();) {
            const Grain& grain = grains_[g];
            const uint64_t grainEnd = grain.outputStart + kGrainFrames;
            if (grainEnd <= receivedFrames_) {
                grains_.erase(grains_.begin() + static_cast<std::ptrdiff_t>(g));
                pendingGrainInputStart_.erase(
                    pendingGrainInputStart_.begin() +
                    static_cast<std::ptrdiff_t>(g));
                continue;
            }
            if (pendingGrainInputStart_[g] == UINT64_MAX) {
                for (std::size_t i = 0; i < frames; ++i) {
                    const uint64_t index = receivedFrames_ + i;
                    if (index < grain.outputStart || index >= grainEnd) continue;
                    const std::size_t offset =
                        static_cast<std::size_t>(index - grain.outputStart) * 2;
                    interleaved[i * 2] += grain.samples[offset];
                    interleaved[i * 2 + 1] += grain.samples[offset + 1];
                }
            }
            ++g;
        }
    }

    void processChunk(const float* left, const float* right,
                      std::size_t inputFrames, std::size_t outputFrames) {
        std::array<std::vector<float>, 2> planar;
        planar[0].assign(outputFrames, 0.0f);
        planar[1].assign(outputFrames, 0.0f);
        ChannelPointers inputs{{const_cast<float*>(left),
                                const_cast<float*>(right)}};
        ChannelPointers outputs{{planar[0].data(), planar[1].data()}};
        stretcher_.process(inputs, static_cast<int>(inputFrames), outputs,
                           static_cast<int>(outputFrames));
        appendRawOutput(planar, outputFrames);
    }

    std::size_t rawOutputTarget(uint64_t processInputFrames) const {
        // Each process() call must keep input/output ratio at the tempo,
        // so raw output tracks only the frames handed to process()
        // (the seek pre-roll frames are not counted here).
        return static_cast<std::size_t>(std::llround(
            static_cast<double>(processInputFrames) / tempo_));
    }

    void processAvailable(bool final) {
        const std::size_t inputLatency =
            static_cast<std::size_t>(stretcher_.inputLatency());
        if (!primed_) {
            if (input_[0].size() < inputLatency && !final) return;
            std::array<std::vector<float>, 2> seekInput;
            seekInput[0].assign(inputLatency, 0.0f);
            seekInput[1].assign(inputLatency, 0.0f);
            const std::size_t available =
                std::min(inputLatency, input_[0].size());
            std::copy_n(input_[0].begin(), available, seekInput[0].begin());
            std::copy_n(input_[1].begin(), available, seekInput[1].begin());
            ChannelPointers inputs{{seekInput[0].data(), seekInput[1].data()}};
            stretcher_.seek(inputs, static_cast<int>(inputLatency), tempo_);
            prerollTotal_ =
                static_cast<std::size_t>(stretcher_.outputLatency());
            prerollRemaining_ = prerollTotal_;
            input_[0].erase(input_[0].begin(),
                            input_[0].begin() + static_cast<std::ptrdiff_t>(available));
            input_[1].erase(input_[1].begin(),
                            input_[1].begin() + static_cast<std::ptrdiff_t>(available));
            primed_ = true;
        }

        while (!input_[0].empty()) {
            const std::size_t maxInputForOutput = static_cast<std::size_t>(
                std::max(64.0, 4096.0 * tempo_));
            const std::size_t chunk =
                std::min({input_[0].size(), std::size_t{1024}, maxInputForOutput});
            processInput_ += chunk;
            const std::size_t target = rawOutputTarget(processInput_);
            const std::size_t outputFrames =
                target > totalRawOutput_ ? target - totalRawOutput_ : 0;
            processChunk(input_[0].data(), input_[1].data(), chunk, outputFrames);
            input_[0].erase(input_[0].begin(),
                            input_[0].begin() + static_cast<std::ptrdiff_t>(chunk));
            input_[1].erase(input_[1].begin(),
                            input_[1].begin() + static_cast<std::ptrdiff_t>(chunk));
        }
        if (final) {
            // Feed inputLatency of silence so processing reaches the end,
            // then flush the remaining output latency. Kept output then
            // totals round(totalInput / tempo), aligned to the start.
            const std::size_t target =
                static_cast<std::size_t>(std::llround(
                    static_cast<double>(totalInput_) / tempo_)) +
                prerollTotal_;
            if (totalRawOutput_ < target) {
                std::vector<float> silence(inputLatency, 0.0f);
                processInput_ += inputLatency;
                const std::size_t silenceTarget =
                    std::min(target, rawOutputTarget(processInput_));
                if (silenceTarget > totalRawOutput_) {
                    processChunk(silence.data(), silence.data(), inputLatency,
                                 silenceTarget - totalRawOutput_);
                }
            }
            if (totalRawOutput_ < target) {
                std::array<std::vector<float>, 2> planar;
                const std::size_t frames = target - totalRawOutput_;
                planar[0].assign(frames, 0.0f);
                planar[1].assign(frames, 0.0f);
                ChannelPointers outputs{{planar[0].data(), planar[1].data()}};
                stretcher_.flush(outputs, static_cast<int>(frames), tempo_);
                appendRawOutput(planar, frames);
            }
        }
    }

    signalsmith::stretch::SignalsmithStretch<float> stretcher_{12345};
    double tempo_ = 1.0;
    double pitchSemitones_ = 0.0;
    std::array<std::vector<float>, 2> input_;
    std::vector<float> output_;
    std::size_t outputHead_ = 0;
    bool primed_ = false;
    bool flushed_ = false;
    uint64_t totalInput_ = 0;
    uint64_t processInput_ = 0;
    std::size_t totalRawOutput_ = 0;
    std::size_t prerollRemaining_ = 0;
    std::size_t prerollTotal_ = 0;
    uint64_t receivedFrames_ = 0;
    std::vector<float> history_;
    uint64_t historyStart_ = 0;
    std::vector<Grain> grains_;
    std::vector<uint64_t> pendingGrainInputStart_;
    float hpState_ = 0.0f;
    float fastEnv_ = 0.0f;
    float slowEnv_ = 0.0f;
    int64_t lastOnset_ = -100000;
    bool transientLayerEnabled_ = true;
};

}  // namespace brickdjp
