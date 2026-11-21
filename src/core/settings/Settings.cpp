#include "core/settings/Settings.h"

#include <array>
#include <cmath>
#include <string_view>

namespace djplayer::settings {
namespace {

template <typename Enum>
struct EnumEntry {
    const char* name;
    Enum value;
};

template <typename Enum, std::size_t Size>
const char* nameOf(Enum value,
                   const std::array<EnumEntry<Enum>, Size>& table) {
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.name;
        }
    }
    return "?";
}

template <typename Enum, std::size_t Size>
bool parseName(std::string_view text,
               Enum& output,
               const std::array<EnumEntry<Enum>, Size>& table) {
    for (const auto& entry : table) {
        if (text == entry.name) {
            output = entry.value;
            return true;
        }
    }
    return false;
}

constexpr std::array<EnumEntry<LoadLock>, 2> kLoadLock{{
    {"UNLOCK", LoadLock::Unlock},
    {"LOCK", LoadLock::Lock},
}};

constexpr std::array<EnumEntry<PlayMode>, 2> kPlayMode{{
    {"SINGLE", PlayMode::Single},
    {"CONTINUE", PlayMode::Continue},
}};

constexpr std::array<EnumEntry<AutoCueLevel>, 9> kAutoCueLevel{{
    {"-78", AutoCueLevel::Minus78},
    {"-72", AutoCueLevel::Minus72},
    {"-66", AutoCueLevel::Minus66},
    {"-60", AutoCueLevel::Minus60},
    {"-54", AutoCueLevel::Minus54},
    {"-48", AutoCueLevel::Minus48},
    {"-42", AutoCueLevel::Minus42},
    {"-36", AutoCueLevel::Minus36},
    {"MEMORY", AutoCueLevel::Memory},
}};

constexpr std::array<EnumEntry<VinylSpeedAdjust>, 3> kVinylSpeedAdjust{{
    {"TOUCH_AND_RELEASE", VinylSpeedAdjust::TouchAndRelease},
    {"TOUCH", VinylSpeedAdjust::Touch},
    {"RELEASE", VinylSpeedAdjust::Release},
}};

constexpr std::array<EnumEntry<PlayerNumber>, 3> kPlayerNumber{{
    {"AUTO", PlayerNumber::Auto},
    {"1", PlayerNumber::One},
    {"2", PlayerNumber::Two},
}};

constexpr std::array<EnumEntry<JogCurve>, 2> kJogCurve{{
    {"LINEAR", JogCurve::Linear},
    {"SQUARE", JogCurve::Square},
}};

constexpr std::array<EnumEntry<JogModel>, 2> kJogModel{{
    {"ANGULAR_VELOCITY", JogModel::AngularVelocity},
    {"POSITION", JogModel::Position},
}};

constexpr std::array<EnumEntry<SliderDirection>, 2> kSliderDirection{{
    {"NORMAL", SliderDirection::Normal},
    {"REVERSED", SliderDirection::Reversed},
}};

constexpr std::array<EnumEntry<StretchQuality>, 3> kStretchQuality{{
    {"HIGH", StretchQuality::High},
    {"STANDARD", StretchQuality::Standard},
    {"LIGHT", StretchQuality::Light},
}};

constexpr std::array<EnumEntry<FontSize>, 3> kFontSize{{
    {"SMALL", FontSize::Small},
    {"MEDIUM", FontSize::Medium},
    {"LARGE", FontSize::Large},
}};

constexpr std::array<EnumEntry<TimeMode>, 2> kTimeMode{{
    {"ELAPSED", TimeMode::Elapsed},
    {"REMAIN", TimeMode::Remain},
}};

constexpr std::array<EnumEntry<TempoRange>, 4> kTempoRange{{
    {"SIX", TempoRange::Six},
    {"TEN", TempoRange::Ten},
    {"SIXTEEN", TempoRange::Sixteen},
    {"WIDE", TempoRange::Wide},
}};

template <typename Enum, std::size_t Size>
bool readEnum(const json::JsonValue& root,
              const char* key,
              Enum& output,
              const std::array<EnumEntry<Enum>, Size>& table,
              std::string& error) {
    const json::JsonValue* value = root.find(key);
    if (value == nullptr) {
        return true;
    }
    const auto text = value->asString();
    if (!text) {
        error = std::string(key) + " must be a string";
        return false;
    }
    if (!parseName(*text, output, table)) {
        error = std::string(key) + " has an invalid value: " + *text;
        return false;
    }
    return true;
}

bool readBool(const json::JsonValue& root,
              const char* key,
              bool& output,
              std::string& error) {
    const json::JsonValue* value = root.find(key);
    if (value == nullptr) {
        return true;
    }
    const auto boolean = value->asBool();
    if (!boolean) {
        error = std::string(key) + " must be a boolean";
        return false;
    }
    output = *boolean;
    return true;
}

bool readInt(const json::JsonValue& root,
             const char* key,
             int& output,
             std::string& error) {
    const json::JsonValue* value = root.find(key);
    if (value == nullptr) {
        return true;
    }
    const auto integer = value->asInt();
    if (!integer) {
        error = std::string(key) + " must be an integer";
        return false;
    }
    output = static_cast<int>(*integer);
    return true;
}

bool readDouble(const json::JsonValue& root,
                const char* key,
                double& output,
                std::string& error) {
    const json::JsonValue* value = root.find(key);
    if (value == nullptr) {
        return true;
    }
    const auto number = value->asNumber();
    if (!number) {
        error = std::string(key) + " must be a number";
        return false;
    }
    output = *number;
    return true;
}

}  // namespace

int currentSchemaVersion() noexcept { return 1; }

Settings factoryDefaults() { return Settings{}; }

bool validate(const Settings& settings, std::string& error) {
    if (settings.schema_version != currentSchemaVersion()) {
        error = "unsupported settings schema_version";
        return false;
    }
    if (settings.lcd_brightness < 1 || settings.lcd_brightness > 5) {
        error = "lcd_brightness must be between 1 and 5";
        return false;
    }
    if (settings.output_att_db != -12 && settings.output_att_db != -9 &&
        settings.output_att_db != -6 && settings.output_att_db != -3 &&
        settings.output_att_db != 0) {
        error = "output_att_db must be one of -12, -9, -6, -3, 0";
        return false;
    }
    if (settings.buffer_frames != 128 && settings.buffer_frames != 256 &&
        settings.buffer_frames != 512) {
        error = "buffer_frames must be 128, 256 or 512";
        return false;
    }
    if (!std::isfinite(settings.jog_deadzone) ||
        settings.jog_deadzone < 0.0 || settings.jog_deadzone > 0.5) {
        error = "jog_deadzone must be between 0.0 and 0.5";
        return false;
    }
    if (settings.pitch_bend_range != PitchBendRange::Four &&
        settings.pitch_bend_range != PitchBendRange::Eight &&
        settings.pitch_bend_range != PitchBendRange::Sixteen) {
        error = "pitch_bend_range must be 4, 8 or 16";
        return false;
    }
    if (settings.remain_warning_seconds != 0 &&
        settings.remain_warning_seconds != 15 &&
        settings.remain_warning_seconds != 30 &&
        settings.remain_warning_seconds != 60) {
        error = "remain_warning_seconds must be 0, 15, 30 or 60";
        return false;
    }
    return true;
}

bool migrate(json::JsonValue& root, std::string& error) {
    if (!root.isObject()) {
        error = "settings root must be a JSON object";
        return false;
    }

    int version = 1;
    if (const json::JsonValue* value = root.find("schema_version")) {
        const auto integer = value->asInt();
        if (!integer) {
            error = "schema_version must be an integer";
            return false;
        }
        version = static_cast<int>(*integer);
    }

    if (version > currentSchemaVersion()) {
        error = "settings were written by a newer version";
        return false;
    }
    if (version < 1) {
        error = "invalid settings schema_version";
        return false;
    }

    // Version 1 is the initial format. Future migrations are applied here in
    // ascending order before the object is read.
    root["schema_version"] =
        json::JsonValue::makeNumber(currentSchemaVersion());
    return true;
}

bool loadFromJson(const json::JsonValue& root,
                  Settings& settings,
                  std::string& error) {
    if (!root.isObject()) {
        error = "settings root must be a JSON object";
        return false;
    }

    Settings parsed = factoryDefaults();
    if (!readInt(root, "schema_version", parsed.schema_version, error)) {
        return false;
    }

    if (!readEnum(root, "load_lock", parsed.load_lock, kLoadLock, error) ||
        !readEnum(root, "play_mode", parsed.play_mode, kPlayMode, error) ||
        !readEnum(root, "auto_cue_level", parsed.auto_cue_level,
                  kAutoCueLevel, error) ||
        !readBool(root, "auto_cue_enabled", parsed.auto_cue_enabled, error) ||
        !readEnum(root, "vinyl_speed_adjust", parsed.vinyl_speed_adjust,
                  kVinylSpeedAdjust, error) ||
        !readInt(root, "lcd_brightness", parsed.lcd_brightness, error) ||
        !readBool(root, "jog_ring_indicator", parsed.jog_ring_indicator,
                  error) ||
        !readEnum(root, "player_number", parsed.player_number, kPlayerNumber,
                  error) ||
        !readInt(root, "output_att_db", parsed.output_att_db, error) ||
        !readInt(root, "buffer_frames", parsed.buffer_frames, error) ||
        !readBool(root, "volume_key_lock", parsed.volume_key_lock, error)) {
        return false;
    }

    if (const json::JsonValue* value = root.find("pitch_bend_range")) {
        const auto integer = value->asInt();
        if (!integer) {
            error = "pitch_bend_range must be an integer";
            return false;
        }
        switch (*integer) {
            case 4:
                parsed.pitch_bend_range = PitchBendRange::Four;
                break;
            case 8:
                parsed.pitch_bend_range = PitchBendRange::Eight;
                break;
            case 16:
                parsed.pitch_bend_range = PitchBendRange::Sixteen;
                break;
            default:
                error = "pitch_bend_range must be 4, 8 or 16";
                return false;
        }
    }

    if (!readDouble(root, "jog_deadzone", parsed.jog_deadzone, error) ||
        !readEnum(root, "jog_curve", parsed.jog_curve, kJogCurve, error) ||
        !readEnum(root, "jog_model", parsed.jog_model, kJogModel, error) ||
        !readEnum(root, "slider_direction", parsed.slider_direction,
                  kSliderDirection, error) ||
        !readBool(root, "keep_tempo_on_load", parsed.keep_tempo_on_load,
                  error) ||
        !readBool(root, "master_tempo_on_startup",
                  parsed.master_tempo_on_startup, error) ||
        !readEnum(root, "stretch_quality", parsed.stretch_quality,
                  kStretchQuality, error) ||
        !readEnum(root, "tempo_range", parsed.tempo_range, kTempoRange, error) ||
        !readEnum(root, "time_mode", parsed.time_mode, kTimeMode, error) ||
        !readInt(root, "remain_warning_seconds",
                 parsed.remain_warning_seconds, error) ||
        !readEnum(root, "list_font_size", parsed.list_font_size, kFontSize,
                  error) ||
        !readBool(root, "quantize_enabled", parsed.quantize_enabled, error)) {
        return false;
    }

    if (!validate(parsed, error)) {
        return false;
    }
    settings = parsed;
    return true;
}

json::JsonValue toJson(const Settings& settings) {
    json::JsonValue root = json::JsonValue::makeObject();
    root["schema_version"] =
        json::JsonValue::makeNumber(settings.schema_version);
    root["load_lock"] =
        json::JsonValue::makeString(nameOf(settings.load_lock, kLoadLock));
    root["play_mode"] =
        json::JsonValue::makeString(nameOf(settings.play_mode, kPlayMode));
    root["auto_cue_level"] = json::JsonValue::makeString(
        nameOf(settings.auto_cue_level, kAutoCueLevel));
    root["auto_cue_enabled"] =
        json::JsonValue::makeBool(settings.auto_cue_enabled);
    root["vinyl_speed_adjust"] = json::JsonValue::makeString(
        nameOf(settings.vinyl_speed_adjust, kVinylSpeedAdjust));
    root["lcd_brightness"] =
        json::JsonValue::makeNumber(settings.lcd_brightness);
    root["jog_ring_indicator"] =
        json::JsonValue::makeBool(settings.jog_ring_indicator);
    root["player_number"] = json::JsonValue::makeString(
        nameOf(settings.player_number, kPlayerNumber));
    root["output_att_db"] =
        json::JsonValue::makeNumber(settings.output_att_db);
    root["buffer_frames"] =
        json::JsonValue::makeNumber(settings.buffer_frames);
    root["volume_key_lock"] =
        json::JsonValue::makeBool(settings.volume_key_lock);
    root["pitch_bend_range"] = json::JsonValue::makeNumber(
        static_cast<int>(settings.pitch_bend_range));
    root["jog_deadzone"] =
        json::JsonValue::makeNumber(settings.jog_deadzone);
    root["jog_curve"] =
        json::JsonValue::makeString(nameOf(settings.jog_curve, kJogCurve));
    root["jog_model"] =
        json::JsonValue::makeString(nameOf(settings.jog_model, kJogModel));
    root["slider_direction"] = json::JsonValue::makeString(
        nameOf(settings.slider_direction, kSliderDirection));
    root["keep_tempo_on_load"] =
        json::JsonValue::makeBool(settings.keep_tempo_on_load);
    root["master_tempo_on_startup"] =
        json::JsonValue::makeBool(settings.master_tempo_on_startup);
    root["stretch_quality"] = json::JsonValue::makeString(
        nameOf(settings.stretch_quality, kStretchQuality));
    root["tempo_range"] =
        json::JsonValue::makeString(nameOf(settings.tempo_range, kTempoRange));
    root["time_mode"] =
        json::JsonValue::makeString(nameOf(settings.time_mode, kTimeMode));
    root["remain_warning_seconds"] =
        json::JsonValue::makeNumber(settings.remain_warning_seconds);
    root["list_font_size"] =
        json::JsonValue::makeString(nameOf(settings.list_font_size, kFontSize));
    root["quantize_enabled"] =
        json::JsonValue::makeBool(settings.quantize_enabled);
    return root;
}

}  // namespace djplayer::settings
