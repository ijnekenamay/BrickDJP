#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace brickdjp {

// Automatic beat-grid refinement around a tapped BPM estimate.
// onset[i] is an onset-strength value at i * framesPerPoint.
// Searches tempo within +/-3% and phase within one beat, maximizing the
// summed onset strength at beat positions. Pure function for testing.
struct GridRefineResult {
    bool refined = false;
    double bpm = 0.0;
    double phaseFrames = 0.0;
    double scoreGain = 0.0;  // refined score / initial score
};

inline GridRefineResult refineGrid(const std::vector<float>& onset,
                                   double framesPerPoint,
                                   double initialBpm,
                                   double initialPhaseFrames,
                                   double sampleRate = 48000.0) {
    GridRefineResult result;
    result.bpm = initialBpm;
    result.phaseFrames = initialPhaseFrames;
    if (onset.size() < 64 || !(initialBpm > 0.0) || !(framesPerPoint > 0.0))
        return result;

    // Smooth onset over +/-2 points so narrow peaks do not alias
    // against the coarse search grid.
    std::vector<float> smooth(onset.size(), 0.0f);
    for (std::size_t i = 0; i < onset.size(); ++i) {
        float sum = 0.0f;
        for (int k = -2; k <= 2; ++k) {
            const long j = static_cast<long>(i) + k;
            if (j >= 0 && j < static_cast<long>(onset.size()))
                sum += onset[static_cast<std::size_t>(j)] *
                       (k == 0 ? 0.4f : (k == 1 || k == -1 ? 0.2f : 0.1f));
        }
        smooth[i] = sum;
    }
    const auto scoreAt = [&](double bpm, double phaseFrames) {
        const double beatFrames = sampleRate * 60.0 / bpm;
        const double beatPoints = beatFrames / framesPerPoint;
        if (!(beatPoints > 1.0)) return 0.0;
        double score = 0.0;
        int beats = 0;
        double pos = std::fmod(phaseFrames / framesPerPoint, beatPoints);
        if (pos < 0.0) pos += beatPoints;
        for (double p = pos; p < static_cast<double>(onset.size());
             p += beatPoints) {
            const std::size_t idx = static_cast<std::size_t>(p + 0.5);
            if (idx < onset.size()) {
                score += smooth[idx];
                ++beats;
            }
        }
        // Normalize by the beat count at the initial tempo, not the
        // candidate's: per-candidate normalization favours slower tempi
        // (fewer beats, each more likely to land on an onset).
        const double expectedBeats =
            static_cast<double>(onset.size()) * framesPerPoint /
            (sampleRate * 60.0 / initialBpm);
        (void)beats;
        return expectedBeats > 0.0 ? score / expectedBeats : 0.0;
    };

    const double initialScore = scoreAt(initialBpm, initialPhaseFrames);
    double bestBpm = initialBpm;
    double bestPhase = initialPhaseFrames;
    double bestScore = initialScore;

    // Coarse-to-fine search: tempo steps then phase steps, two rounds.
    double tempoRange = 0.03;   // +/-3%
    double phaseRange = 0.5;    // +/- half beat, as fraction of beat
    double centerBpm = initialBpm;
    double centerPhase = initialPhaseFrames;
    for (int round = 0; round < 3; ++round) {
        const double beatFrames = sampleRate * 60.0 / centerBpm;
        for (int ti = -20; ti <= 20; ++ti) {
            const double bpm = centerBpm * (1.0 + tempoRange * ti / 20.0);
            for (int pi = -20; pi <= 20; ++pi) {
                const double phase =
                    centerPhase + phaseRange * beatFrames * pi / 20.0;
                const double score = scoreAt(bpm, phase);
                if (score > bestScore) {
                    bestScore = score;
                    bestBpm = bpm;
                    bestPhase = phase;
                }
            }
        }
        centerBpm = bestBpm;
        centerPhase = bestPhase;
        tempoRange *= 0.2;
        phaseRange *= 0.2;
    }

    if (initialScore > 0.0 && bestScore > initialScore * 1.02) {
        result.refined = true;
        result.bpm = bestBpm;
        const double beatFrames = sampleRate * 60.0 / bestBpm;
        double phase = std::fmod(bestPhase, beatFrames);
        if (phase < 0.0) phase += beatFrames;
        result.phaseFrames = phase;
        result.scoreGain = bestScore / initialScore;
    }
    return result;
}

} // namespace brickdjp
