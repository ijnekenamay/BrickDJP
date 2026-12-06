#pragma once

#include "core/CueStore.h"

#include <algorithm>
#include <cstdint>

namespace brickdjp {

constexpr uint32_t kLoopTapMaxMs = 350;

struct LoopStateView {
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    LoopStage stage = LoopStage::None;
};

struct LoopCycleOutcome {
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    LoopStage stage = LoopStage::None;
    bool apply = false;
    bool active = false;
    const char* status = "";
};

// IN -> OUT (start) -> EXIT -> RELOOP. Position must already be quantized.
inline LoopCycleOutcome cycleLoop(LoopStateView state, uint64_t position,
                                  uint64_t frames) {
    LoopCycleOutcome result{state.loopIn, state.loopOut, state.stage, false, false, ""};
    if (frames == 0) return result;
    const uint64_t clamped = std::min(position, frames - 1);

    switch (state.stage) {
        case LoopStage::None:
            result.loopIn = clamped;
            result.loopOut = 0;
            result.stage = LoopStage::InSet;
            result.apply = true;
            result.status = "LOOP IN SET";
            break;
        case LoopStage::InSet:
            if (clamped > state.loopIn && clamped < frames) {
                result.loopOut = clamped;
                result.stage = LoopStage::Active;
                result.active = true;
                result.apply = true;
                result.status = "LOOP START";
            } else {
                result.loopOut = 0;
                result.stage = LoopStage::InSet;
                result.apply = true;
                result.status = "SET LOOP OUT AFTER IN";
            }
            break;
        case LoopStage::Active:
            result.stage = LoopStage::Exited;
            result.apply = true;
            result.status = "LOOP EXIT";
            break;
        case LoopStage::Exited:
            if (state.loopOut > state.loopIn) {
                result.stage = LoopStage::Active;
                result.active = true;
                result.apply = true;
                result.status = "LOOP RELOOP";
            } else {
                result.loopIn = clamped;
                result.loopOut = 0;
                result.stage = LoopStage::InSet;
                result.apply = true;
                result.status = "LOOP IN SET";
            }
            break;
    }
    return result;
}

struct LoopLengthOutcome {
    enum class Status : uint8_t {
        Applied,
        NeedBpm,
        NoTrack,
        NoLoop
    };

    Status status = Status::NoLoop;
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    LoopStage stage = LoopStage::None;
    bool active = false;
    bool beatLoopStarted = false;
};

// Right stick: double/halve the stored loop length. BPM is required for both
// this and starting a fresh 4-beat Beat Loop. The manually set IN/OUT range is
// left untouched when BPM is unset.
inline LoopLengthOutcome adjustLoopLength(LoopStateView state, bool bpmSet,
                                          uint64_t position, uint64_t frames,
                                          double beatFrames, bool doubleLength) {
    LoopLengthOutcome result;
    result.loopIn = state.loopIn;
    result.loopOut = state.loopOut;
    result.stage = state.stage;
    result.active = state.stage == LoopStage::Active;
    if (!bpmSet) {
        result.status = LoopLengthOutcome::Status::NeedBpm;
        return result;
    }
    if (frames == 0 || beatFrames <= 0.0) {
        result.status = LoopLengthOutcome::Status::NoTrack;
        return result;
    }

    if (state.stage == LoopStage::None || state.stage == LoopStage::InSet ||
        state.loopOut <= state.loopIn) {
        const double beatLength = beatFrames * 4.0;
        uint64_t length = static_cast<uint64_t>(std::max(1.0, beatLength));
        uint64_t in = state.stage == LoopStage::InSet
            ? state.loopIn : std::min(position, frames - 1);
        if (length > frames) length = frames;
        if (in >= frames) in = frames - 1;
        if (in + length > frames) {
            length = frames - in;
            if (length == 0) {
                in = 0;
                length = frames;
            }
        }
        result.loopIn = in;
        result.loopOut = in + length;
        result.stage = LoopStage::Active;
        result.active = true;
        result.beatLoopStarted = true;
        result.status = LoopLengthOutcome::Status::Applied;
        return result;
    }

    const uint64_t length = state.loopOut - state.loopIn;
    uint64_t nextLength = doubleLength
        ? std::min(length * 2, frames - state.loopIn)
        : std::max<uint64_t>(1, length / 2);
    if (nextLength == 0) nextLength = 1;
    if (nextLength > frames - state.loopIn) nextLength = frames - state.loopIn;
    result.loopOut = state.loopIn + nextLength;
    result.stage = state.stage;
    result.active = state.stage == LoopStage::Active;
    result.status = LoopLengthOutcome::Status::Applied;
    return result;
}

} // namespace brickdjp
