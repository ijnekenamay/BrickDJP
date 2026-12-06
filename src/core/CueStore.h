#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace brickdjp {

// Hot Cue / loop state machine. None: no IN point. InSet: IN only.
// Active: IN..OUT loop running. Exited: IN..OUT stored but not looping.
enum class LoopStage : uint8_t {
    None = 0,
    InSet = 1,
    Active = 2,
    Exited = 3
};

struct CueRecord {
    bool saved = false;
    std::array<int64_t, 8> hotCues{{-1, -1, -1, -1, -1, -1, -1, -1}};
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    LoopStage loopStage = LoopStage::None;
};

// Per-track cache beside the waveform/BPM caches (".cues" extension).
std::filesystem::path cueCachePath(const std::filesystem::path& cacheDirectory,
                                   const std::filesystem::path& track);

// Missing, corrupt, truncated or wrong-version files yield false (= unset).
bool readCueRecord(const std::filesystem::path& file, CueRecord& record);

// Writes through a temporary file and renames it over the target.
bool writeCueRecord(const std::filesystem::path& file, const CueRecord& record,
                    std::string& error);

} // namespace brickdjp
