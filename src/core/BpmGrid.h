#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace brickdjp {

// ---- BPM / beat-grid constants (single place to adjust) -----------------------
constexpr double kGridSampleRate = 48000.0;
// Accepted tap range. Intervals outside it are not used.
constexpr double kTapMinBpm = 40.0;
constexpr double kTapMaxBpm = 250.0;
constexpr uint32_t kTapMinIntervalMs = static_cast<uint32_t>(60000.0 / kTapMaxBpm);  // 240
constexpr uint32_t kTapMaxIntervalMs = static_cast<uint32_t>(60000.0 / kTapMinBpm);  // 1500
constexpr uint32_t kTapResetMs = 2000;           // a longer pause starts a new tap run
constexpr std::size_t kTapMaxIntervals = 8;      // median over the latest 8 intervals
constexpr std::size_t kTapConfirmIntervals = 3;  // 4 taps = confirmed
// Delay between the audio position and what is audible; subtracted from tap positions.
constexpr double kOutputLatencyMs = 0.0;
// Stored BPM limits (taps, x2, /2 and fine edits are all clamped to these).
constexpr double kBpmMin = 30.0;
constexpr double kBpmMax = 300.0;
constexpr double kBpmFineStep = 0.01;
constexpr double kBpmCoarseStep = 0.1;
constexpr double kPhaseFineMs = 1.0;
constexpr double kPhaseCoarseMs = 10.0;
constexpr uint32_t kClearBpmHoldMs = 1000;
constexpr uint32_t kSetBpmHintMs = 1000;
// Tap events older than this (ms) are treated as this old when compensating position.
constexpr uint32_t kMaxTapEventAgeMs = 500;

// "----" while unset, otherwise two decimals.
inline std::string formatBpmText(double bpm) {
    char buffer[32]{};
    if (std::isfinite(bpm) && bpm > 0.0 && bpm < 1000.0) std::snprintf(buffer, sizeof(buffer), "%.2f", bpm);
    else std::snprintf(buffer, sizeof(buffer), "----");
    return buffer;
}

inline double beatFramesFor(double bpm) { return kGridSampleRate * 60.0 / bpm; }

// Wraps a phase into [0, beatFrames).
inline double wrapPhase(double phase, double beatFrames) {
    if (!(beatFrames > 0.0) || !std::isfinite(phase)) return 0.0;
    double wrapped = phase - std::floor(phase / beatFrames) * beatFrames;
    if (wrapped < 0.0 || wrapped >= beatFrames) wrapped = 0.0;
    return wrapped;
}

// Original track BPM from a BPM tapped while the deck ran at tempoPercent.
// Returns 0 when the correction is not possible.
inline double originalBpmFromTap(double tappedBpm, double tempoPercent) {
    const double factor = 1.0 + tempoPercent / 100.0;
    if (!(factor > 0.01) || !std::isfinite(tappedBpm)) return 0.0;
    return tappedBpm / factor;
}

// Song position (frames) at the moment of a tap: the audio position read at
// handling time, moved back by the event age and the output latency.
inline int64_t tapSongPosition(uint64_t audioPosition, uint32_t nowMs, uint32_t eventMs,
                               double playbackRate, double outputLatencyMs) {
    const uint32_t age = std::min<uint32_t>(nowMs - eventMs, kMaxTapEventAgeMs);
    const double back = (static_cast<double>(age) + outputLatencyMs) *
                        kGridSampleRate / 1000.0 * playbackRate;
    const double position = static_cast<double>(audioPosition) - back;
    return position > 0.0 ? static_cast<int64_t>(position) : 0;
}

inline double medianOf(std::vector<double> values) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
}

class TapTracker {
public:
    struct Result {
        bool updated = false;    // a BPM estimate is available
        bool confirmed = false;  // at least kTapConfirmIntervals + 1 taps
        double bpm = 0.0;        // as tapped (no tempo% correction)
        std::size_t intervals = 0;
        double spreadMs = 0.0;   // std-dev of intervals (jitter indicator)
        bool snappedUsed = false;
    };

    // timestampMs is the SDL event timestamp. songPosition is the position in
    // the track at the tap, or nullopt when the deck is stopped.
    bool active() const { return taps_ > 0; }
    Result tap(uint32_t timestampMs, std::optional<int64_t> songPosition,
               bool positionSnapped = false) {
        Result result;
        if (taps_ > 0) {
            const uint32_t gap = timestampMs - lastTimestamp_;  // wraps safely
            if (gap < kTapMinIntervalMs) return result;  // bounce / double tap: ignored
            if (gap >= kTapResetMs || gap > kTapMaxIntervalMs) {
                reset();
            } else {
                intervals_.push_back(static_cast<double>(gap));
                if (intervals_.size() > kTapMaxIntervals) intervals_.erase(intervals_.begin());
            }
        }
        lastTimestamp_ = timestampMs;
        ++taps_;
        if (tapTimes_.empty()) firstTimestamp_ = timestampMs;
        tapTimes_.push_back(static_cast<double>(timestampMs - firstTimestamp_));
        if (tapTimes_.size() > kTapMaxIntervals + 1) tapTimes_.erase(tapTimes_.begin());
        if (songPosition) {
            positions_.push_back(static_cast<double>(*songPosition));
            snapped_.push_back(positionSnapped);
            if (positions_.size() > kTapMaxIntervals) {
                positions_.erase(positions_.begin());
                snapped_.erase(snapped_.begin());
            }
        }
        result.intervals = intervals_.size();
        if (!intervals_.empty()) {
            result.updated = true;
            // Least-squares slope over all tap times: far less jitter than
            // the median of individual intervals.
            double interval = medianOf(intervals_);
            if (tapTimes_.size() >= 3) {
                const double n = static_cast<double>(tapTimes_.size());
                double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
                for (std::size_t i = 0; i < tapTimes_.size(); ++i) {
                    const double x = static_cast<double>(i);
                    const double y = tapTimes_[i];
                    sx += x; sy += y; sxx += x * x; sxy += x * y;
                }
                const double denom = n * sxx - sx * sx;
                if (denom > 0.0) {
                    const double slope = (n * sxy - sx * sy) / denom;
                    if (slope > 0.0) interval = slope;
                }
            }
            result.bpm = 60000.0 / interval;
            result.confirmed = intervals_.size() >= kTapConfirmIntervals;
            double mean = 0.0;
            for (double v : intervals_) mean += v;
            mean /= static_cast<double>(intervals_.size());
            double var = 0.0;
            for (double v : intervals_) var += (v - mean) * (v - mean);
            result.spreadMs = std::sqrt(var / static_cast<double>(intervals_.size()));
        }
        return result;
    }

    void reset() {
        taps_ = 0;
        tapTimes_.clear();
        intervals_.clear();
        positions_.clear();
        snapped_.clear();
    }

    // Beat length from snapped tap positions: when every recent tap was
    // snapped to a real onset, position differences carry no human
    // jitter or output-latency error, unlike tap timestamps.
    bool snappedBeatFrames(double& out) const {
        if (positions_.size() < 3) return false;
        std::vector<double> diffs;
        for (std::size_t i = 1; i < positions_.size(); ++i) {
            if (!snapped_[i] || !snapped_[i - 1]) continue;
            const double diff = positions_[i] - positions_[i - 1];
            if (diff > 0.0) diffs.push_back(diff);
        }
        if (diffs.size() < 2) return false;
        out = medianOf(diffs);
        return out > 0.0;
    }

    std::size_t intervalCount() const { return intervals_.size(); }

    // Median (circular) of the tap positions modulo the beat length.
    bool phase(double beatFrames, double& out) const {
        if (positions_.empty() || !(beatFrames > 0.0)) return false;
        const double base = wrapPhase(positions_.front(), beatFrames);
        std::vector<double> deviations;
        deviations.reserve(positions_.size());
        for (double position : positions_) {
            double d = wrapPhase(position - positions_.front(), beatFrames);
            if (d >= beatFrames / 2.0) d -= beatFrames;
            deviations.push_back(d);
        }
        out = wrapPhase(base + medianOf(deviations), beatFrames);
        return true;
    }

private:
    std::size_t taps_ = 0;
    uint32_t lastTimestamp_ = 0;
    std::vector<double> intervals_;
    std::vector<double> tapTimes_;
    uint32_t firstTimestamp_ = 0;
    std::vector<double> positions_;
    std::vector<bool> snapped_;
};

// BPM state of the loaded track. app.bpm mirrors `bpm` (0 while unset).
struct BpmModel {
    bool set = false;
    double bpm = 0.0;       // original (tempo 0%) BPM
    int64_t phase = 0;      // first-beat position in frames, in [0, beat)
    bool dirty = false;     // needs saving
    TapTracker tap;

    void clear() {
        set = false;
        bpm = 0.0;
        phase = 0;
        tap.reset();
        dirty = true;
    }
    void load(double storedBpm, int64_t storedPhase) {
        set = true;
        bpm = storedBpm;
        phase = storedPhase;
        dirty = false;
        tap.reset();
    }
    void unset() {
        set = false;
        bpm = 0.0;
        phase = 0;
        dirty = false;
        tap.reset();
    }
    void wrap() {
        if (set) phase = static_cast<int64_t>(wrapPhase(static_cast<double>(phase),
                                                         beatFramesFor(bpm)));
    }

    // Handles one tap. While playing the tempo % is compensated and the grid
    // phase comes from the tap positions; stopped taps only set the BPM and
    // put the phase on stoppedPhase (cue point or track start).
    TapTracker::Result tapAt(uint32_t timestampMs, std::optional<int64_t> songPosition,
                             double tempoPercent, int64_t stoppedPhase,
                             bool positionSnapped = false) {
        const bool playing = songPosition.has_value();
        TapTracker::Result r = tap.tap(timestampMs, songPosition, positionSnapped);
        if (!r.updated) return r;
        double value = playing ? originalBpmFromTap(r.bpm, tempoPercent) : r.bpm;
        double beatFrames = 0.0;
        if (playing && tap.snappedBeatFrames(beatFrames)) {
            // Snapped positions are in track frames, so this is already
            // the original BPM; no tempo% correction applies.
            value = kGridSampleRate * 60.0 / beatFrames;
            r.snappedUsed = true;
        }
        if (!(value >= kBpmMin && value <= kBpmMax)) {
            r.updated = false;
            return r;
        }
        bpm = value;
        set = true;
        double phaseOut = 0.0;
        if (playing && tap.phase(beatFramesFor(bpm), phaseOut)) {
            phase = static_cast<int64_t>(phaseOut);
        } else {
            phase = stoppedPhase;
            wrap();
        }
        dirty = true;
        return r;
    }

    bool scale(double factor) {
        if (!set) return false;
        const double next = std::clamp(bpm * factor, kBpmMin, kBpmMax);
        if (next == bpm) return false;
        bpm = next;
        wrap();
        dirty = true;
        return true;
    }
    bool nudge(double delta) {
        if (!set) return false;
        const double next = std::round(std::clamp(bpm + delta, kBpmMin, kBpmMax) * 100.0) / 100.0;
        if (next == bpm) return false;
        bpm = next;
        wrap();
        dirty = true;
        return true;
    }
    bool shiftPhaseMs(double ms) {
        if (!set) return false;
        const double beat = beatFramesFor(bpm);
        phase = static_cast<int64_t>(wrapPhase(
            static_cast<double>(phase) + ms * kGridSampleRate / 1000.0, beat));
        dirty = true;
        return true;
    }
};

} // namespace brickdjp
