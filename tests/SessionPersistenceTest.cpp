#include "core/SessionPersistence.h"
#include "core/themes.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

bool sameState(const brickdjp::SessionState& left,
               const brickdjp::SessionState& right) {
    return left.trackPath == right.trackPath &&
           left.position == right.position &&
           std::abs(left.bpm - right.bpm) < 1.0e-12 &&
           std::abs(left.originalBpm - right.originalBpm) < 1.0e-12 &&
           std::abs(left.tempoPercent - right.tempoPercent) < 1.0e-12 &&
           left.tempoRangeIndex == right.tempoRangeIndex &&
           left.masterTempo == right.masterTempo &&
           left.wasPlaying == right.wasPlaying &&
           left.cuePosition == right.cuePosition &&
           left.loopIn == right.loopIn &&
           left.loopOut == right.loopOut &&
           left.loopEnabled == right.loopEnabled &&
           left.hotCues == right.hotCues;
}

} // namespace

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory = std::filesystem::temp_directory_path() /
        ("brickdjp-session-test-" + std::to_string(stamp));
    const auto path = directory / "session.state";
    brickdjp::SessionState expected;
    expected.trackPath = std::filesystem::u8path("C:/music/夜の曲.wav");
    expected.position = 1234567;
    expected.bpm = 127.25;
    expected.originalBpm = 124.0;
    expected.tempoPercent = -3.42;
    expected.tempoRangeIndex = 2;
    expected.masterTempo = true;
    expected.wasPlaying = true;
    expected.cuePosition = 80000;
    expected.loopIn = 100000;
    expected.loopOut = 200000;
    expected.loopEnabled = true;
    expected.hotCues = {{-1, 2000, 4000, -1, 8000, 10000, 12000, 14000}};

    std::string error;
    brickdjp::SessionState loaded;
    if (!brickdjp::saveSessionState(path, expected, error) ||
        !brickdjp::loadSessionState(path, loaded, error) ||
        !sameState(expected, loaded)) {
        std::cerr << "Session state round trip failed: " << error << '\n';
        return 1;
    }

    expected.position = 7654321;
    expected.wasPlaying = false;
    if (!brickdjp::saveSessionState(path, expected, error) ||
        !brickdjp::loadSessionState(path, loaded, error) ||
        !sameState(expected, loaded)) {
        std::cerr << "Atomic session replacement failed: " << error << '\n';
        return 1;
    }

    {
        std::ofstream corrupt(path, std::ios::binary | std::ios::trunc);
        corrupt << "invalid state";
    }
    if (brickdjp::loadSessionState(path, loaded, error) || error.empty()) {
        std::cerr << "Invalid session state was not reported\n";
        return 1;
    }

    const auto rangePath = directory / "tempo-range.txt";
    int range = 0;
    if (brickdjp::loadTempoRange(rangePath, range) ||
        !brickdjp::saveTempoRange(rangePath, 3, error) ||
        !brickdjp::loadTempoRange(rangePath, range) || range != 3 ||
        brickdjp::saveTempoRange(rangePath, 4, error)) {
        std::cerr << "Tempo range persistence failed\n";
        return 1;
    }
    {
        std::ofstream corrupt(rangePath, std::ios::binary | std::ios::trunc);
        corrupt << "99";
    }
    range = 1;
    if (brickdjp::loadTempoRange(rangePath, range) || range != 1) {
        std::cerr << "Invalid tempo range was accepted\n";
        return 1;
    }

    const auto themePath = directory / "theme.txt";
    int theme = 0;
    if (brickdjp::loadThemeIndex(themePath, theme) ||
        !brickdjp::saveThemeIndex(themePath, 7, error) ||
        !brickdjp::loadThemeIndex(themePath, theme) || theme != 7 ||
        brickdjp::saveThemeIndex(themePath, static_cast<int>(brickdjp::kThemeCount), error)) {
        std::cerr << "Theme persistence failed\n";
        return 1;
    }
    {
        std::ofstream corrupt(themePath, std::ios::binary | std::ios::trunc);
        corrupt << "99";
    }
    theme = 2;
    if (brickdjp::loadThemeIndex(themePath, theme) || theme != 2) {
        std::cerr << "Invalid theme was accepted\n";
        return 1;
    }
    std::filesystem::remove(themePath);

    const auto eqPath = directory / "eq-settings.txt";
    brickdjp::EqSettings eq;
    eq.preset = brickdjp::EqPreset::User;
    eq.bypass = true;
    eq.userOverallGainDb = -2.5f;
    eq.userBands[0].frequency = 65.0f;
    eq.userBands[0].gainDb = 3.0f;
    eq.userBands[4].q = 1.25f;
    brickdjp::EqSettings loadedEq;
    if (!brickdjp::saveEqSettings(eqPath, eq, error) ||
        !brickdjp::loadEqSettings(eqPath, loadedEq) ||
        loadedEq.preset != brickdjp::EqPreset::User || !loadedEq.bypass ||
        loadedEq.userOverallGainDb != -2.5f ||
        loadedEq.userBands[0].frequency != 65.0f ||
        loadedEq.userBands[0].gainDb != 3.0f ||
        loadedEq.userBands[4].q != 1.25f) {
        std::cerr << "EQ persistence failed: " << error << '\n';
        return 1;
    }
    {
        std::ofstream corrupt(eqPath, std::ios::binary | std::ios::trunc);
        corrupt << "broken";
    }
    loadedEq.preset = brickdjp::EqPreset::Donshari;
    if (brickdjp::loadEqSettings(eqPath, loadedEq) ||
        loadedEq.preset != brickdjp::EqPreset::Donshari) {
        std::cerr << "Invalid EQ settings were accepted\n";
        return 1;
    }
    std::filesystem::remove(eqPath);

    const auto keyMapPath = directory / "keymap.txt";
    brickdjp::KeyMap keyMap = brickdjp::defaultKeyMap();
    brickdjp::assignKeyBinding(keyMap, brickdjp::InputAction::Play,
                               brickdjp::FunctionModifier,
                               brickdjp::InputButton::X);
    brickdjp::KeyMap loadedKeyMap = brickdjp::defaultKeyMap();
    if (!brickdjp::saveKeyMap(keyMapPath, keyMap, error) ||
        !brickdjp::loadKeyMap(keyMapPath, loadedKeyMap) ||
        loadedKeyMap[0].modifiers != brickdjp::FunctionModifier ||
        loadedKeyMap[0].button != brickdjp::InputButton::X ||
        !brickdjp::validKeyMap(loadedKeyMap)) {
        std::cerr << "Key map persistence failed: " << error << '\n';
        return 1;
    }
    {
        std::ofstream corrupt(keyMapPath, std::ios::binary | std::ios::trunc);
        corrupt << "broken";
    }
    if (brickdjp::loadKeyMap(keyMapPath, loadedKeyMap) ||
        loadedKeyMap[0].button != brickdjp::InputButton::X) {
        std::cerr << "Invalid key map was accepted\n";
        return 1;
    }
    std::filesystem::remove(keyMapPath);

    const auto keepAlivePath = directory / "dac-keep-alive.txt";
    int keepAlive = 0;
    if (!brickdjp::saveDacKeepAlive(keepAlivePath, 2, error) ||
        !brickdjp::loadDacKeepAlive(keepAlivePath, keepAlive) ||
        keepAlive != 2) {
        std::cerr << "DAC keep-alive persistence failed: " << error << '\n';
        return 1;
    }
    std::filesystem::remove(keepAlivePath);

    std::error_code cleanupError;
    std::filesystem::remove(rangePath, cleanupError);
    std::filesystem::remove(path, cleanupError);
    if (cleanupError) {
        std::cerr << "Could not remove session test file: "
                  << cleanupError.message() << '\n';
        return 1;
    }
    std::filesystem::remove(directory, cleanupError);
    if (cleanupError) {
        std::cerr << "Could not remove session test directory: "
                  << cleanupError.message() << '\n';
        return 1;
    }
    return 0;
}
