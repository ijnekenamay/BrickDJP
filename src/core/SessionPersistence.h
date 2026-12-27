#pragma once

#include "audio/ParametricEq.h"
#include "input/input_map.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace brickdjp {

struct SessionState {
    unsigned int sourceVersion = 2;
    std::filesystem::path trackPath;
    uint64_t position = 0;
    double bpm = 124.0;
    double originalBpm = 124.0;
    double tempoPercent = 0.0;
    int tempoRangeIndex = 0;
    bool masterTempo = false;
    bool wasPlaying = false;
    uint64_t cuePosition = 0;
    uint64_t loopIn = 0;
    uint64_t loopOut = 0;
    bool loopEnabled = false;
    std::array<int64_t, 8> hotCues{{-1, -1, -1, -1, -1, -1, -1, -1}};
};

std::filesystem::path defaultSessionPath();
bool loadSessionState(const std::filesystem::path& path, SessionState& state,
                      std::string& error);
bool saveSessionState(const std::filesystem::path& path, const SessionState& state,
                      std::string& error);
bool loadTempoRange(const std::filesystem::path& path, int& index);
bool saveTempoRange(const std::filesystem::path& path, int index, std::string& error);
bool loadThemeIndex(const std::filesystem::path& path, int& index);
bool saveThemeIndex(const std::filesystem::path& path, int index, std::string& error);
bool loadEqSettings(const std::filesystem::path& path, EqSettings& settings);
bool saveEqSettings(const std::filesystem::path& path, const EqSettings& settings,
                    std::string& error);
bool loadDacKeepAlive(const std::filesystem::path& path, int& level);
bool saveDacKeepAlive(const std::filesystem::path& path, int level,
                      std::string& error);
bool loadKeyMap(const std::filesystem::path& path, KeyMap& map);
bool saveKeyMap(const std::filesystem::path& path, const KeyMap& map,
                std::string& error);

} // namespace brickdjp
