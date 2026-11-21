#include "core/settings/Settings.h"
#include "core/settings/SettingsStore.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#ifndef DJPLAYER_DEFAULTS_PATH
#error "DJPLAYER_DEFAULTS_PATH must point at config/defaults.json"
#endif

namespace {

using djplayer::settings::AutoCueLevel;
using djplayer::settings::LoadLock;
using djplayer::settings::PlayMode;
using djplayer::settings::Settings;
using djplayer::settings::SettingsStore;

const char* gTestName = "startup";

void expect(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "settings test failed: %s\n", gTestName);
        std::abort();
    }
}

std::string resolveDefaultsPath() {
    const std::string macroPath = DJPLAYER_DEFAULTS_PATH;
    std::error_code ec;
    if (std::filesystem::exists(std::filesystem::u8path(macroPath), ec)) {
        return macroPath;
    }
    const std::string candidates[] = {
        "defaults.json",
        "tests/defaults.json",
        "config/defaults.json",
        "../config/defaults.json",
        "../../config/defaults.json",
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(std::filesystem::u8path(candidate), ec)) {
            return candidate;
        }
    }
    return macroPath;
}

std::string readFile(const std::string& path) {
    const std::filesystem::path filePath = std::filesystem::u8path(path);
    std::ifstream file(filePath, std::ios::binary);
    expect(static_cast<bool>(file));
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

void writeFile(const std::string& path, const std::string& text) {
    const std::filesystem::path filePath = std::filesystem::u8path(path);
    std::ofstream file(filePath, std::ios::binary | std::ios::trunc);
    expect(static_cast<bool>(file));
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    file.flush();
    expect(static_cast<bool>(file));
}

Settings loadOrAbort(const std::string& text) {
    Settings settings;
    std::string error;
    if (!SettingsStore::loadText(text, settings, error)) {
        std::fprintf(stderr, "load error: %s\n", error.c_str());
        std::abort();
    }
    expect(error.empty());
    return settings;
}

void expectRejected(const std::string& text, const std::string& needle) {
    Settings settings = djplayer::settings::factoryDefaults();
    settings.lcd_brightness = 5;
    std::string error;
    expect(!SettingsStore::loadText(text, settings, error));
    expect(!error.empty());
    expect(error.find(needle) != std::string::npos);
    // A rejected file must never modify the in-memory settings.
    expect(settings.lcd_brightness == 5);
}

void testFactoryDefaultsMatchFile() {
    gTestName = "factory defaults";
    const std::string path = resolveDefaultsPath();
    gTestName = "factory defaults: parse file";
    const std::string text = readFile(path);
    const Settings fromFile = loadOrAbort(text);
    const Settings defaults = djplayer::settings::factoryDefaults();

    gTestName = "factory defaults: file roundtrip";
    const std::string serialized = SettingsStore::toText(defaults);
    expect(SettingsStore::toText(fromFile) == serialized);

    // The checked-in file must stay byte-identical to the serialized defaults
    // so the single source of truth cannot drift.
    gTestName = "factory defaults: byte identical";
    if (text != serialized) {
        std::fprintf(stderr, "---file---\n%s---expected---\n%s\n", text.c_str(),
                     serialized.c_str());
    }
    expect(text == serialized);

    gTestName = "factory defaults: values";

    expect(defaults.schema_version ==
           djplayer::settings::currentSchemaVersion());
    expect(defaults.load_lock == LoadLock::Unlock);
    expect(defaults.play_mode == PlayMode::Single);
    expect(defaults.auto_cue_level == AutoCueLevel::Memory);
    expect(defaults.auto_cue_enabled == false);
    expect(defaults.output_att_db == -6);
    expect(defaults.buffer_frames == 256);
    expect(defaults.remain_warning_seconds == 30);
    expect(defaults.quantize_enabled == false);
}

void testRoundTrip() {
    gTestName = "round trip";
    Settings settings = djplayer::settings::factoryDefaults();
    settings.load_lock = LoadLock::Lock;
    settings.play_mode = PlayMode::Continue;
    settings.auto_cue_level = AutoCueLevel::Minus42;
    settings.auto_cue_enabled = true;
    settings.lcd_brightness = 5;
    settings.jog_ring_indicator = false;
    settings.output_att_db = -12;
    settings.buffer_frames = 512;
    settings.volume_key_lock = false;
    settings.pitch_bend_range = djplayer::settings::PitchBendRange::Sixteen;
    settings.jog_deadzone = 0.25;
    settings.jog_curve = djplayer::settings::JogCurve::Square;
    settings.jog_model = djplayer::settings::JogModel::Position;
    settings.slider_direction = djplayer::settings::SliderDirection::Reversed;
    settings.keep_tempo_on_load = true;
    settings.master_tempo_on_startup = true;
    settings.stretch_quality = djplayer::settings::StretchQuality::High;
    settings.tempo_range = djplayer::settings::TempoRange::Wide;
    settings.time_mode = djplayer::settings::TimeMode::Remain;
    settings.remain_warning_seconds = 60;
    settings.list_font_size = djplayer::settings::FontSize::Large;
    settings.quantize_enabled = true;

    const std::string text = SettingsStore::toText(settings);
    const Settings loaded = loadOrAbort(text);
    expect(SettingsStore::toText(loaded) == text);
}

void testMissingKeysUseDefaults() {
    gTestName = "missing keys";
    const Settings defaults = djplayer::settings::factoryDefaults();
    const Settings loaded = loadOrAbort("{}");
    expect(SettingsStore::toText(loaded) == SettingsStore::toText(defaults));

    const Settings partial = loadOrAbort("{\"lcd_brightness\":5}");
    expect(partial.lcd_brightness == 5);
    expect(partial.output_att_db == defaults.output_att_db);
    expect(partial.schema_version == defaults.schema_version);
}

void testInvalidValues() {
    gTestName = "invalid values";
    expectRejected("{\"load_lock\":\"BAD\"}", "load_lock");
    expectRejected("{\"lcd_brightness\":\"3\"}", "lcd_brightness");
    expectRejected("{\"lcd_brightness\":9}", "lcd_brightness");
    expectRejected("{\"lcd_brightness\":0}", "lcd_brightness");
    expectRejected("{\"output_att_db\":-7}", "output_att_db");
    expectRejected("{\"buffer_frames\":64}", "buffer_frames");
    expectRejected("{\"jog_deadzone\":0.9}", "jog_deadzone");
    expectRejected("{\"jog_deadzone\":\"0.1\"}", "jog_deadzone");
    expectRejected("{\"pitch_bend_range\":6}", "pitch_bend_range");
    expectRejected("{\"pitch_bend_range\":\"8\"}", "pitch_bend_range");
    expectRejected("{\"remain_warning_seconds\":45}",
                   "remain_warning_seconds");
    expectRejected("{\"auto_cue_enabled\":1}", "auto_cue_enabled");
    expectRejected("{\"schema_version\":2}", "newer");
    expectRejected("{\"schema_version\":0}", "schema_version");
    expectRejected("{\"schema_version\":\"1\"}", "schema_version");
    expectRejected("[]", "object");
    expectRejected("{\"load_lock\":\"UNLOCK\",\"load_lock\":\"LOCK\"}",
                   "duplicate");
}

void testMigration() {
    gTestName = "migration";
    Settings settings;
    std::string error;
    expect(SettingsStore::loadText("{\"lcd_brightness\":5}", settings, error));
    expect(settings.schema_version ==
           djplayer::settings::currentSchemaVersion());
    expect(settings.lcd_brightness == 5);

    // Unknown keys are forward compatible and ignored.
    const Settings unknown = loadOrAbort("{\"future_key\":123}");
    expect(SettingsStore::toText(unknown) ==
           SettingsStore::toText(djplayer::settings::factoryDefaults()));
}

void testSaveAndLoad() {
    gTestName = "save and load";
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "djplayer_settings_tests";
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);

    const std::filesystem::path nested = root / "nested" / "settings.json";
    Settings settings = djplayer::settings::factoryDefaults();
    settings.lcd_brightness = 4;
    settings.buffer_frames = 128;

    std::string error;
    expect(SettingsStore::save(nested.string(), settings, error));
    expect(error.empty());
    expect(std::filesystem::exists(nested));
    expect(!std::filesystem::exists(nested.string() + ".tmp"));

    Settings loaded;
    expect(SettingsStore::load(nested.string(), loaded, error));
    expect(SettingsStore::toText(loaded) == SettingsStore::toText(settings));

    // Saving over an existing file must replace it.
    settings.lcd_brightness = 2;
    expect(SettingsStore::save(nested.string(), settings, error));
    expect(SettingsStore::load(nested.string(), loaded, error));
    expect(loaded.lcd_brightness == 2);

    // A corrupt file is rejected without touching the destination value.
    writeFile(nested.string(), "{not json");
    loaded.lcd_brightness = 5;
    expect(!SettingsStore::load(nested.string(), loaded, error));
    expect(!error.empty());
    expect(loaded.lcd_brightness == 5);

    // A missing file is reported and leaves settings untouched.
    error.clear();
    loaded.lcd_brightness = 5;
    expect(!SettingsStore::load((root / "missing.json").string(), loaded,
                                error));
    expect(!error.empty());
    expect(loaded.lcd_brightness == 5);

    // Invalid in-memory values are rejected before touching the disk.
    Settings invalid = djplayer::settings::factoryDefaults();
    invalid.buffer_frames = 64;
    error.clear();
    expect(!SettingsStore::save((root / "invalid.json").string(), invalid,
                                error));
    expect(!error.empty());
    expect(!std::filesystem::exists(root / "invalid.json"));

    std::filesystem::remove_all(root, ignored);
}

}  // namespace

int main() {
    testFactoryDefaultsMatchFile();
    testRoundTrip();
    testMissingKeysUseDefaults();
    testInvalidValues();
    testMigration();
    testSaveAndLoad();
    return 0;
}
