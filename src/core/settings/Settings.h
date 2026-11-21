#pragma once

#include "core/util/Json.h"

#include <cstdint>
#include <string>

namespace djplayer::settings {

enum class LoadLock {
    Unlock,
    Lock,
};

enum class PlayMode {
    Single,
    Continue,
};

enum class AutoCueLevel {
    Minus78,
    Minus72,
    Minus66,
    Minus60,
    Minus54,
    Minus48,
    Minus42,
    Minus36,
    Memory,
};

enum class VinylSpeedAdjust {
    TouchAndRelease,
    Touch,
    Release,
};

enum class PlayerNumber {
    Auto,
    One,
    Two,
};

enum class PitchBendRange {
    Four = 4,
    Eight = 8,
    Sixteen = 16,
};

enum class JogCurve {
    Linear,
    Square,
};

enum class JogModel {
    AngularVelocity,
    Position,
};

enum class SliderDirection {
    Normal,
    Reversed,
};

enum class StretchQuality {
    High,
    Standard,
    Light,
};

enum class FontSize {
    Small,
    Medium,
    Large,
};

enum class TimeMode {
    Elapsed,
    Remain,
};

enum class TempoRange {
    Six,
    Ten,
    Sixteen,
    Wide,
};

// Phase 1 settings. Factory values are mirrored in config/defaults.json, which
// is the single source of truth (SPEC §4.6). The test suite compares this
// structure with the JSON file so the two cannot drift silently.
struct Settings {
    int schema_version{1};

    LoadLock load_lock{LoadLock::Unlock};
    PlayMode play_mode{PlayMode::Single};
    AutoCueLevel auto_cue_level{AutoCueLevel::Memory};
    bool auto_cue_enabled{false};
    VinylSpeedAdjust vinyl_speed_adjust{VinylSpeedAdjust::Touch};

    int lcd_brightness{3};
    bool jog_ring_indicator{true};
    PlayerNumber player_number{PlayerNumber::Auto};

    int output_att_db{-6};
    int buffer_frames{256};
    bool volume_key_lock{true};

    PitchBendRange pitch_bend_range{PitchBendRange::Eight};
    double jog_deadzone{0.10};
    JogCurve jog_curve{JogCurve::Linear};
    JogModel jog_model{JogModel::AngularVelocity};
    SliderDirection slider_direction{SliderDirection::Normal};
    bool keep_tempo_on_load{false};
    bool master_tempo_on_startup{false};
    StretchQuality stretch_quality{StretchQuality::Standard};

    TempoRange tempo_range{TempoRange::Six};
    TimeMode time_mode{TimeMode::Elapsed};
    int remain_warning_seconds{30};
    FontSize list_font_size{FontSize::Medium};

    bool quantize_enabled{false};
};

[[nodiscard]] int currentSchemaVersion() noexcept;
[[nodiscard]] Settings factoryDefaults();

[[nodiscard]] bool validate(const Settings& settings, std::string& error);
[[nodiscard]] bool loadFromJson(const json::JsonValue& root,
                                Settings& settings,
                                std::string& error);
[[nodiscard]] json::JsonValue toJson(const Settings& settings);

// Migrates a parsed settings object in place. Missing schema_version is
// treated as version 1; newer versions are rejected so an old binary cannot
// overwrite data written by a newer one.
[[nodiscard]] bool migrate(json::JsonValue& root, std::string& error);

}  // namespace djplayer::settings
