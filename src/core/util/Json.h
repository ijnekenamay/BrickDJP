#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace djplayer::json {

enum class JsonType {
    Null,
    Bool,
    Number,
    String,
    Array,
    Object,
};

// Small, dependency-free JSON value used for settings, keymaps and user data.
// It intentionally supports the JSON subset needed by the project and rejects
// duplicate object keys, trailing garbage and excessive nesting.
class JsonValue {
public:
    JsonValue() = default;

    static JsonValue makeObject();
    static JsonValue makeArray();
    static JsonValue makeString(std::string value);
    static JsonValue makeNumber(double value);
    static JsonValue makeBool(bool value);

    [[nodiscard]] static std::optional<JsonValue> parse(
        std::string_view text, std::string& error);

    [[nodiscard]] std::string dump(int indent = 2) const;

    [[nodiscard]] JsonType type() const noexcept { return type_; }
    [[nodiscard]] bool isNull() const noexcept {
        return type_ == JsonType::Null;
    }
    [[nodiscard]] bool isObject() const noexcept {
        return type_ == JsonType::Object;
    }
    [[nodiscard]] bool isArray() const noexcept {
        return type_ == JsonType::Array;
    }
    [[nodiscard]] bool isString() const noexcept {
        return type_ == JsonType::String;
    }
    [[nodiscard]] bool isNumber() const noexcept {
        return type_ == JsonType::Number;
    }
    [[nodiscard]] bool isBool() const noexcept {
        return type_ == JsonType::Bool;
    }

    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept;
    JsonValue& operator[](std::string key);
    void push(JsonValue value);

    [[nodiscard]] std::optional<bool> asBool() const noexcept;
    [[nodiscard]] std::optional<double> asNumber() const noexcept;
    [[nodiscard]] std::optional<std::int64_t> asInt() const noexcept;
    [[nodiscard]] std::optional<std::string> asString() const;

    [[nodiscard]] const std::vector<JsonValue>& array() const noexcept {
        return array_;
    }
    [[nodiscard]] const std::map<std::string, JsonValue>& object() const
        noexcept {
        return object_;
    }

private:
    void dumpTo(std::string& output, int indent, int level) const;

    JsonType type_{JsonType::Null};
    bool bool_{false};
    double number_{0.0};
    std::string string_;
    std::vector<JsonValue> array_;
    std::map<std::string, JsonValue> object_;
};

}  // namespace djplayer::json
