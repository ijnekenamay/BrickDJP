#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace brickdjp {

struct BpmRecord {
    bool saved = false;       // true: value was set by the user and stored
    double bpm = 0.0;         // original (tempo 0%) BPM
    int64_t phaseFrames = 0;  // first-beat position in frames
};

// Cache file for a track, using the same identity (path, size, mtime) as the
// detail waveform cache. The extension is ".bpm".
std::filesystem::path bpmCachePath(const std::filesystem::path& cacheDirectory,
                                   const std::filesystem::path& track);

// Missing, corrupt, truncated or wrong-version files yield false (= unset).
bool readBpmRecord(const std::filesystem::path& file, BpmRecord& record);

// Writes through a temporary file and renames it over the target.
bool writeBpmRecord(const std::filesystem::path& file, const BpmRecord& record,
                    std::string& error);

} // namespace brickdjp
