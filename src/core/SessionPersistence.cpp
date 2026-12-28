#include "core/SessionPersistence.h"

#include "core/themes.h"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace brickdjp {
namespace {

constexpr const char* kSessionMagic = "BRICKDJP_SESSION";
constexpr unsigned int kSessionVersion = 2;

bool validState(const SessionState& state) {
    constexpr double tempoRanges[] = {6.0, 10.0, 16.0, 100.0};
    // BPM 0 means unset; otherwise it must be inside the usual range.
    const auto bpmOk = [](double value) {
        return std::isfinite(value) && (value == 0.0 || (value >= 30.0 && value <= 300.0));
    };
    if (state.trackPath.empty() ||
        !bpmOk(state.bpm) || !bpmOk(state.originalBpm) ||
        !std::isfinite(state.tempoPercent) ||
        state.tempoRangeIndex < 0 || state.tempoRangeIndex > 3 ||
        state.tempoPercent < -tempoRanges[state.tempoRangeIndex] ||
        state.tempoPercent > tempoRanges[state.tempoRangeIndex] ||
        (state.loopEnabled && state.loopOut <= state.loopIn)) {
        return false;
    }
    for (int64_t cue : state.hotCues) {
        if (cue < -1) return false;
    }
    return true;
}

bool replaceFile(const std::filesystem::path& temporary,
                 const std::filesystem::path& destination,
                 std::string& error) {
#if defined(_WIN32)
    if (!MoveFileExW(temporary.c_str(), destination.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "SESSION REPLACE FAILED: " +
                std::system_category().message(static_cast<int>(GetLastError()));
        return false;
    }
#else
    std::error_code renameError;
    std::filesystem::rename(temporary, destination, renameError);
    if (renameError) {
        error = "SESSION REPLACE FAILED: " + renameError.message();
        return false;
    }
#endif
    return true;
}

} // namespace

std::filesystem::path defaultSessionPath() {
#if defined(_WIN32)
    const char* localAppData = std::getenv("LOCALAPPDATA");
    if (localAppData && *localAppData) {
        return std::filesystem::path(localAppData) / "BrickDJP" / "session.state";
    }
#else
    const char* stateHome = std::getenv("XDG_STATE_HOME");
    if (stateHome && *stateHome) {
        return std::filesystem::path(stateHome) / "brickdjp" / "session.state";
    }
#endif
    const char* home = std::getenv("HOME");
    if (home && *home) {
#if defined(_WIN32)
        return std::filesystem::path(home) / "AppData" / "Local" /
               "BrickDJP" / "session.state";
#else
        return std::filesystem::path(home) / ".local" / "state" /
               "brickdjp" / "session.state";
#endif
    }
    return "brickdjp-session.state";
}

bool loadSessionState(const std::filesystem::path& path, SessionState& state,
                      std::string& error) {
    error.clear();
    std::error_code existsError;
    if (!std::filesystem::exists(path, existsError)) {
        if (existsError) error = "SESSION CHECK FAILED: " + existsError.message();
        return false;
    }

    std::ifstream file(path, std::ios::binary);
    file.imbue(std::locale::classic());
    if (!file) {
        error = "SESSION OPEN FAILED";
        return false;
    }

    SessionState loaded;
    std::string magic;
    unsigned int version = 0;
    std::string trackPath;
    int masterTempo = 0;
    int wasPlaying = 0;
    int loopEnabled = 0;
    file >> magic >> version >> std::quoted(trackPath)
         >> loaded.position >> loaded.bpm >> loaded.originalBpm
         >> loaded.tempoPercent >> loaded.tempoRangeIndex
         >> masterTempo >> wasPlaying >> loaded.cuePosition
         >> loaded.loopIn >> loaded.loopOut >> loopEnabled;
    for (int64_t& cue : loaded.hotCues) file >> cue;
    file >> std::ws;
    if (!file || !file.eof() || magic != kSessionMagic ||
        (version != 1 && version != kSessionVersion) || masterTempo < 0 || masterTempo > 1 ||
        wasPlaying < 0 || wasPlaying > 1 || loopEnabled < 0 || loopEnabled > 1) {
        error = "SESSION FILE IS INVALID";
        return false;
    }

    try {
        loaded.trackPath = std::filesystem::u8path(trackPath);
    } catch (const std::filesystem::filesystem_error& exception) {
        error = std::string("SESSION PATH IS INVALID: ") + exception.what();
        return false;
    }
    loaded.masterTempo = masterTempo != 0;
    loaded.sourceVersion = version;
    loaded.wasPlaying = wasPlaying != 0;
    loaded.loopEnabled = loopEnabled != 0;
    if (!validState(loaded)) {
        error = "SESSION VALUES ARE INVALID";
        return false;
    }
    state = std::move(loaded);
    return true;
}

bool saveSessionState(const std::filesystem::path& path, const SessionState& state,
                      std::string& error) {
    error.clear();
    if (path.empty() || !validState(state)) {
        error = "SESSION VALUES ARE INVALID";
        return false;
    }

    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code directoryError;
        std::filesystem::create_directories(parent, directoryError);
        if (directoryError) {
            error = "SESSION DIRECTORY CREATE FAILED: " + directoryError.message();
            return false;
        }
    }

    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.imbue(std::locale::classic());
        if (!file) {
            error = "SESSION TEMP FILE OPEN FAILED";
            return false;
        }
        file << kSessionMagic << ' ' << kSessionVersion << '\n'
             << std::quoted(state.trackPath.u8string()) << '\n'
             << state.position << ' '
             << std::setprecision(std::numeric_limits<double>::max_digits10)
             << state.bpm << ' ' << state.originalBpm << ' ' << state.tempoPercent << ' '
             << state.tempoRangeIndex << ' ' << (state.masterTempo ? 1 : 0) << ' '
             << (state.wasPlaying ? 1 : 0) << ' ' << state.cuePosition << ' '
             << state.loopIn << ' ' << state.loopOut << ' '
             << (state.loopEnabled ? 1 : 0);
        for (int64_t cue : state.hotCues) file << ' ' << cue;
        file << '\n';
        file.flush();
        if (!file) {
            error = "SESSION TEMP FILE WRITE FAILED";
            file.close();
            std::error_code cleanupError;
            std::filesystem::remove(temporary, cleanupError);
            return false;
        }
    }

    if (!replaceFile(temporary, path, error)) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        return false;
    }
    return true;
}

// Last-used tempo range (0..3). Kept apart from the session so it survives
// abnormal exits that skip session restore.
bool loadIndexFile(const std::filesystem::path& path, int count, int& index) {
    std::ifstream file(path);
    int value = -1;
    if (!file || !(file >> value) || value < 0 || value >= count) return false;
    index = value;
    return true;
}

bool saveIndexFile(const std::filesystem::path& path, int index, int count,
                   const char* invalidMessage, const char* writeMessage,
                   std::string& error) {
    if (index < 0 || index >= count) {
        error = invalidMessage;
        return false;
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << index << '\n';
        file.flush();
        if (!file) {
            error = writeMessage;
            file.close();
            std::error_code cleanupError;
            std::filesystem::remove(temporary, cleanupError);
            return false;
        }
    }
    if (!replaceFile(temporary, path, error)) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        return false;
    }
    return true;
}

bool loadTempoRange(const std::filesystem::path& path, int& index) {
    return loadIndexFile(path, 4, index);
}

bool saveTempoRange(const std::filesystem::path& path, int index, std::string& error) {
    return saveIndexFile(path, index, 4, "TEMPO RANGE INVALID",
                         "TEMPO RANGE WRITE FAILED", error);
}

bool loadThemeIndex(const std::filesystem::path& path, int& index) {
    return loadIndexFile(path, static_cast<int>(kThemeCount), index);
}

bool saveThemeIndex(const std::filesystem::path& path, int index, std::string& error) {
    return saveIndexFile(path, index, static_cast<int>(kThemeCount),
                         "THEME INVALID", "THEME WRITE FAILED", error);
}

bool loadDacKeepAlive(const std::filesystem::path& path, int& level) {
    return loadIndexFile(path, 3, level);
}

bool saveDacKeepAlive(const std::filesystem::path& path, int level,
                      std::string& error) {
    return saveIndexFile(path, level, 3, "DAC KEEP ALIVE INVALID",
                         "DAC KEEP ALIVE WRITE FAILED", error);
}

bool loadEqSettings(const std::filesystem::path& path, EqSettings& settings) {
    std::ifstream file(path, std::ios::binary);
    file.imbue(std::locale::classic());
    if (!file) return false;
    std::string magic;
    unsigned int version = 0;
    int preset = 0;
    int bypass = 0;
    EqSettings loaded;
    file >> magic >> version >> preset >> bypass >> loaded.userOverallGainDb;
    for (EqBand& band : loaded.userBands)
        file >> band.frequency >> band.gainDb >> band.q;
    file >> std::ws;
    if (!file || !file.eof() || magic != "BRICKDJP_EQ" || version != 1 ||
        preset < 0 || preset > 3 || bypass < 0 || bypass > 1) {
        return false;
    }
    loaded.preset = static_cast<EqPreset>(preset);
    loaded.bypass = bypass != 0;
    sanitizeEqSettings(loaded);
    settings = loaded;
    return true;
}

bool saveEqSettings(const std::filesystem::path& path,
                    const EqSettings& settings, std::string& error) {
    error.clear();
    EqSettings sanitized = settings;
    sanitizeEqSettings(sanitized);
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code directoryError;
        std::filesystem::create_directories(parent, directoryError);
        if (directoryError) {
            error = "EQ DIRECTORY CREATE FAILED: " + directoryError.message();
            return false;
        }
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.imbue(std::locale::classic());
        if (!file) {
            error = "EQ TEMP FILE OPEN FAILED";
            return false;
        }
        file << "BRICKDJP_EQ 1\n"
             << static_cast<int>(sanitized.preset) << ' '
             << (sanitized.bypass ? 1 : 0) << ' '
             << std::setprecision(9) << sanitized.userOverallGainDb << '\n';
        for (const EqBand& band : sanitized.userBands) {
            file << band.frequency << ' ' << band.gainDb << ' ' << band.q
                 << '\n';
        }
        file.flush();
        if (!file) {
            error = "EQ WRITE FAILED";
            file.close();
            std::error_code cleanupError;
            std::filesystem::remove(temporary, cleanupError);
            return false;
        }
    }
    if (!replaceFile(temporary, path, error)) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        return false;
    }
    return true;
}

bool loadKeyMap(const std::filesystem::path& path, KeyMap& map) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::string magic;
    unsigned int version = 0;
    file >> magic >> version;
    KeyMap loaded = defaultKeyMap();
    for (KeyBinding& binding : loaded) {
        int action = -1;
        int modifiers = -1;
        int button = -1;
        file >> action >> modifiers >> button;
        if (!file && file.eof()) break;  // older file: rest stays default
        if (!file || action != static_cast<int>(binding.action) ||
            modifiers < 0 || modifiers > 7 ||
            button < 0 || button >= kInputButtonCount) {
            return false;
        }
        binding.modifiers = static_cast<uint8_t>(modifiers);
        binding.button = static_cast<InputButton>(button);
    }
    file.clear();
    file >> std::ws;
    if (!file.eof() || magic != "BRICKDJP_KEYMAP" || version != 1 ||
        !validKeyMap(loaded)) {
        return false;
    }
    map = loaded;
    return true;
}

bool saveKeyMap(const std::filesystem::path& path, const KeyMap& map,
                std::string& error) {
    error.clear();
    if (!validKeyMap(map)) {
        error = "KEY MAP INVALID";
        return false;
    }
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code directoryError;
        std::filesystem::create_directories(parent, directoryError);
        if (directoryError) {
            error = "KEY MAP DIRECTORY CREATE FAILED: " +
                    directoryError.message();
            return false;
        }
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            error = "KEY MAP TEMP FILE OPEN FAILED";
            return false;
        }
        file << "BRICKDJP_KEYMAP 1\n";
        for (const KeyBinding& binding : map) {
            file << static_cast<int>(binding.action) << ' '
                 << static_cast<int>(binding.modifiers) << ' '
                 << static_cast<int>(binding.button) << '\n';
        }
        file.flush();
        if (!file) {
            error = "KEY MAP WRITE FAILED";
            file.close();
            std::error_code cleanupError;
            std::filesystem::remove(temporary, cleanupError);
            return false;
        }
    }
    if (!replaceFile(temporary, path, error)) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        return false;
    }
    return true;
}

} // namespace brickdjp
