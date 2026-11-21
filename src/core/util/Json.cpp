#include "core/util/Json.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace djplayer::json {
namespace {

constexpr int kMaxDepth = 64;

void appendUtf8(std::string& output, std::uint32_t code_point) {
    if (code_point <= 0x7F) {
        output.push_back(static_cast<char>(code_point));
    } else if (code_point <= 0x7FF) {
        output.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
        output.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else if (code_point <= 0xFFFF) {
        output.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
        output.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else {
        output.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
        output.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
}

void appendEscapedString(std::string& output, std::string_view value) {
    output.push_back('"');
    for (const char raw : value) {
        const auto character = static_cast<unsigned char>(raw);
        switch (character) {
            case '"':
                output += "\\\"";
                break;
            case '\\':
                output += "\\\\";
                break;
            case '\b':
                output += "\\b";
                break;
            case '\f':
                output += "\\f";
                break;
            case '\n':
                output += "\\n";
                break;
            case '\r':
                output += "\\r";
                break;
            case '\t':
                output += "\\t";
                break;
            default:
                if (character < 0x20) {
                    constexpr char kHex[] = "0123456789abcdef";
                    output += "\\u00";
                    output.push_back(kHex[(character >> 4) & 0x0F]);
                    output.push_back(kHex[character & 0x0F]);
                } else {
                    output.push_back(raw);
                }
                break;
        }
    }
    output.push_back('"');
}

class Parser {
public:
    Parser(std::string_view text, std::string& error)
        : text_(text), error_(error) {}

    std::optional<JsonValue> parse() {
        skipWhitespace();
        auto value = parseValue(0);
        if (!value) {
            return std::nullopt;
        }
        skipWhitespace();
        if (position_ != text_.size()) {
            fail("trailing characters after JSON value");
            return std::nullopt;
        }
        return value;
    }

private:
    bool fail(const char* message) {
        if (error_.empty()) {
            error_ = std::string(message) + " at offset " +
                     std::to_string(position_);
        }
        return false;
    }

    void skipWhitespace() noexcept {
        while (position_ < text_.size()) {
            const char character = text_[position_];
            if (character != ' ' && character != '\n' && character != '\r' &&
                character != '\t') {
                break;
            }
            ++position_;
        }
    }

    bool consume(char expected) noexcept {
        if (position_ >= text_.size() || text_[position_] != expected) {
            return false;
        }
        ++position_;
        return true;
    }

    std::optional<JsonValue> parseValue(int depth) {
        if (depth > kMaxDepth) {
            fail("JSON nesting is too deep");
            return std::nullopt;
        }
        skipWhitespace();
        if (position_ >= text_.size()) {
            fail("unexpected end of JSON");
            return std::nullopt;
        }

        switch (text_[position_]) {
            case '{':
                return parseObject(depth + 1);
            case '[':
                return parseArray(depth + 1);
            case '"': {
                auto value = parseString();
                if (!value) {
                    return std::nullopt;
                }
                return JsonValue::makeString(std::move(*value));
            }
            case 't':
                if (!consumeLiteral("true")) {
                    return std::nullopt;
                }
                return JsonValue::makeBool(true);
            case 'f':
                if (!consumeLiteral("false")) {
                    return std::nullopt;
                }
                return JsonValue::makeBool(false);
            case 'n':
                if (!consumeLiteral("null")) {
                    return std::nullopt;
                }
                return JsonValue{};
            default:
                return parseNumber();
        }
    }

    bool consumeLiteral(std::string_view literal) {
        if (text_.substr(position_, literal.size()) != literal) {
            return fail("invalid JSON literal");
        }
        position_ += literal.size();
        return true;
    }

    std::optional<JsonValue> parseObject(int depth) {
        ++position_;  // '{'
        JsonValue object = JsonValue::makeObject();
        skipWhitespace();
        if (consume('}')) {
            return object;
        }

        while (true) {
            skipWhitespace();
            if (position_ >= text_.size() || text_[position_] != '"') {
                fail("expected object key string");
                return std::nullopt;
            }
            auto key = parseString();
            if (!key) {
                return std::nullopt;
            }
            skipWhitespace();
            if (!consume(':')) {
                fail("expected ':' after object key");
                return std::nullopt;
            }
            auto value = parseValue(depth);
            if (!value) {
                return std::nullopt;
            }
            if (object.find(*key) != nullptr) {
                fail("duplicate object key");
                return std::nullopt;
            }
            object[std::move(*key)] = std::move(*value);

            skipWhitespace();
            if (consume('}')) {
                return object;
            }
            if (!consume(',')) {
                fail("expected ',' or '}' in object");
                return std::nullopt;
            }
        }
    }

    std::optional<JsonValue> parseArray(int depth) {
        ++position_;  // '['
        JsonValue array = JsonValue::makeArray();
        skipWhitespace();
        if (consume(']')) {
            return array;
        }

        while (true) {
            auto value = parseValue(depth);
            if (!value) {
                return std::nullopt;
            }
            array.push(std::move(*value));

            skipWhitespace();
            if (consume(']')) {
                return array;
            }
            if (!consume(',')) {
                fail("expected ',' or ']' in array");
                return std::nullopt;
            }
        }
    }

    std::optional<std::string> parseString() {
        if (!consume('"')) {
            fail("expected string");
            return std::nullopt;
        }

        std::string output;
        while (position_ < text_.size()) {
            const char character = text_[position_++];
            if (character == '"') {
                return output;
            }
            if (static_cast<unsigned char>(character) < 0x20) {
                fail("unescaped control character in string");
                return std::nullopt;
            }
            if (character != '\\') {
                output.push_back(character);
                continue;
            }

            if (position_ >= text_.size()) {
                fail("unterminated escape sequence");
                return std::nullopt;
            }
            const char escaped = text_[position_++];
            switch (escaped) {
                case '"':
                    output.push_back('"');
                    break;
                case '\\':
                    output.push_back('\\');
                    break;
                case '/':
                    output.push_back('/');
                    break;
                case 'b':
                    output.push_back('\b');
                    break;
                case 'f':
                    output.push_back('\f');
                    break;
                case 'n':
                    output.push_back('\n');
                    break;
                case 'r':
                    output.push_back('\r');
                    break;
                case 't':
                    output.push_back('\t');
                    break;
                case 'u': {
                    auto code_point = parseHex4();
                    if (!code_point) {
                        return std::nullopt;
                    }
                    std::uint32_t value = *code_point;
                    if (value >= 0xD800 && value <= 0xDBFF) {
                        const std::size_t saved = position_;
                        if (position_ + 1 < text_.size() &&
                            text_[position_] == '\\' &&
                            text_[position_ + 1] == 'u') {
                            position_ += 2;
                            auto low = parseHex4();
                            if (low && *low >= 0xDC00 && *low <= 0xDFFF) {
                                value = 0x10000 + ((value - 0xD800) << 10) +
                                        (*low - 0xDC00);
                            } else {
                                position_ = saved;
                                value = 0xFFFD;
                            }
                        } else {
                            value = 0xFFFD;
                        }
                    } else if (value >= 0xDC00 && value <= 0xDFFF) {
                        value = 0xFFFD;
                    }
                    appendUtf8(output, value);
                    break;
                }
                default:
                    fail("invalid escape sequence");
                    return std::nullopt;
            }
        }

        fail("unterminated string");
        return std::nullopt;
    }

    std::optional<std::uint32_t> parseHex4() {
        if (position_ + 4 > text_.size()) {
            fail("incomplete \\u escape");
            return std::nullopt;
        }
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index) {
            const char character = text_[position_++];
            value <<= 4;
            if (character >= '0' && character <= '9') {
                value |= static_cast<std::uint32_t>(character - '0');
            } else if (character >= 'a' && character <= 'f') {
                value |= static_cast<std::uint32_t>(character - 'a' + 10);
            } else if (character >= 'A' && character <= 'F') {
                value |= static_cast<std::uint32_t>(character - 'A' + 10);
            } else {
                fail("invalid hexadecimal digit in \\u escape");
                return std::nullopt;
            }
        }
        return value;
    }

    std::optional<JsonValue> parseNumber() {
        const std::size_t start = position_;
        if (position_ < text_.size() && text_[position_] == '-') {
            ++position_;
        }
        while (position_ < text_.size() && text_[position_] >= '0' &&
               text_[position_] <= '9') {
            ++position_;
        }
        if (position_ < text_.size() && text_[position_] == '.') {
            ++position_;
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        }
        if (position_ < text_.size() &&
            (text_[position_] == 'e' || text_[position_] == 'E')) {
            ++position_;
            if (position_ < text_.size() &&
                (text_[position_] == '+' || text_[position_] == '-')) {
                ++position_;
            }
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        }

        if (position_ == start) {
            fail("invalid JSON value");
            return std::nullopt;
        }

        const std::string token(text_.substr(start, position_ - start));
        char* end = nullptr;
        errno = 0;
        const double value = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || errno == ERANGE ||
            !std::isfinite(value)) {
            fail("invalid JSON number");
            return std::nullopt;
        }
        return JsonValue::makeNumber(value);
    }

    std::string_view text_;
    std::string& error_;
    std::size_t position_{0};
};

}  // namespace

JsonValue JsonValue::makeObject() {
    JsonValue value;
    value.type_ = JsonType::Object;
    return value;
}

JsonValue JsonValue::makeArray() {
    JsonValue value;
    value.type_ = JsonType::Array;
    return value;
}

JsonValue JsonValue::makeString(std::string text) {
    JsonValue value;
    value.type_ = JsonType::String;
    value.string_ = std::move(text);
    return value;
}

JsonValue JsonValue::makeNumber(double number) {
    JsonValue value;
    value.type_ = JsonType::Number;
    value.number_ = number;
    return value;
}

JsonValue JsonValue::makeBool(bool boolean) {
    JsonValue value;
    value.type_ = JsonType::Bool;
    value.bool_ = boolean;
    return value;
}

std::optional<JsonValue> JsonValue::parse(std::string_view text,
                                          std::string& error) {
    error.clear();
    Parser parser(text, error);
    return parser.parse();
}

const JsonValue* JsonValue::find(std::string_view key) const noexcept {
    if (type_ != JsonType::Object) {
        return nullptr;
    }
    const auto iterator = object_.find(std::string(key));
    return iterator == object_.end() ? nullptr : &iterator->second;
}

JsonValue& JsonValue::operator[](std::string key) {
    if (type_ != JsonType::Object) {
        *this = makeObject();
    }
    return object_[std::move(key)];
}

void JsonValue::push(JsonValue value) {
    if (type_ != JsonType::Array) {
        *this = makeArray();
    }
    array_.push_back(std::move(value));
}

std::optional<bool> JsonValue::asBool() const noexcept {
    if (type_ != JsonType::Bool) {
        return std::nullopt;
    }
    return bool_;
}

std::optional<double> JsonValue::asNumber() const noexcept {
    if (type_ != JsonType::Number) {
        return std::nullopt;
    }
    return number_;
}

std::optional<std::int64_t> JsonValue::asInt() const noexcept {
    if (type_ != JsonType::Number || std::floor(number_) != number_) {
        return std::nullopt;
    }
    if (number_ < static_cast<double>(INT64_MIN) ||
        number_ > static_cast<double>(INT64_MAX)) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(number_);
}

std::optional<std::string> JsonValue::asString() const {
    if (type_ != JsonType::String) {
        return std::nullopt;
    }
    return string_;
}

std::string JsonValue::dump(int indent) const {
    std::string output;
    dumpTo(output, indent, 0);
    return output;
}

void JsonValue::dumpTo(std::string& output, int indent, int level) const {
    switch (type_) {
        case JsonType::Null:
            output += "null";
            break;
        case JsonType::Bool:
            output += bool_ ? "true" : "false";
            break;
        case JsonType::Number: {
            if (!std::isfinite(number_)) {
                output += "null";
                break;
            }
            if (std::floor(number_) == number_ &&
                std::fabs(number_) < 1.0e15) {
                output += std::to_string(static_cast<long long>(number_));
            } else {
                std::ostringstream stream;
                stream << std::setprecision(15) << number_;
                output += stream.str();
            }
            break;
        }
        case JsonType::String:
            appendEscapedString(output, string_);
            break;
        case JsonType::Array: {
            if (array_.empty()) {
                output += "[]";
                break;
            }
            output.push_back('[');
            const bool pretty = indent > 0;
            for (std::size_t index = 0; index < array_.size(); ++index) {
                if (pretty) {
                    output.push_back('\n');
                    output.append(
                        static_cast<std::size_t>(indent * (level + 1)), ' ');
                }
                array_[index].dumpTo(output, indent, level + 1);
                if (index + 1 < array_.size()) {
                    output.push_back(',');
                }
            }
            if (pretty) {
                output.push_back('\n');
                output.append(static_cast<std::size_t>(indent * level), ' ');
            }
            output.push_back(']');
            break;
        }
        case JsonType::Object: {
            if (object_.empty()) {
                output += "{}";
                break;
            }
            output.push_back('{');
            const bool pretty = indent > 0;
            std::size_t index = 0;
            for (const auto& entry : object_) {
                if (pretty) {
                    output.push_back('\n');
                    output.append(
                        static_cast<std::size_t>(indent * (level + 1)), ' ');
                }
                appendEscapedString(output, entry.first);
                output += pretty ? ": " : ":";
                entry.second.dumpTo(output, indent, level + 1);
                if (++index < object_.size()) {
                    output.push_back(',');
                }
            }
            if (pretty) {
                output.push_back('\n');
                output.append(static_cast<std::size_t>(indent * level), ' ');
            }
            output.push_back('}');
            break;
        }
    }
}

}  // namespace djplayer::json
