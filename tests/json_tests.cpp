#include "core/util/Json.h"

#include <cstdlib>
#include <string>

namespace {

using djplayer::json::JsonType;
using djplayer::json::JsonValue;

void expect(bool condition) {
    if (!condition) {
        std::abort();
    }
}

JsonValue parseOrAbort(const std::string& text) {
    std::string error;
    auto value = JsonValue::parse(text, error);
    expect(value.has_value());
    expect(error.empty());
    return *value;
}

void expectRejected(const std::string& text) {
    std::string error;
    const auto value = JsonValue::parse(text, error);
    expect(!value.has_value());
    expect(!error.empty());
}

void testScalars() {
    const JsonValue null = parseOrAbort("null");
    expect(null.isNull());

    const JsonValue boolean = parseOrAbort("true");
    expect(boolean.isBool());
    expect(boolean.asBool() == true);

    const JsonValue number = parseOrAbort("-12.5e1");
    expect(number.isNumber());
    expect(number.asNumber() == -125.0);

    const JsonValue text = parseOrAbort("\"hello\"");
    expect(text.isString());
    expect(text.asString() == "hello");
}

void testObjectAndArray() {
    const JsonValue root = parseOrAbort(
        "{\"name\":\"track\",\"items\":[1,2,3],\"nested\":{\"ok\":true}}");
    expect(root.isObject());
    expect(root.object().size() == 3);

    const JsonValue* name = root.find("name");
    expect(name != nullptr);
    expect(name->asString() == "track");

    const JsonValue* items = root.find("items");
    expect(items != nullptr);
    expect(items->isArray());
    expect(items->array().size() == 3);
    expect(items->array()[1].asInt() == 2);

    const JsonValue* nested = root.find("nested");
    expect(nested != nullptr);
    expect(nested->find("ok") != nullptr);
    expect(nested->find("ok")->asBool() == true);

    expect(root.find("missing") == nullptr);
}

void testStringEscapes() {
    const JsonValue escaped = parseOrAbort(
        "\"quote:\\\" slash:\\\\ solidus:\\/ newline:\\n tab:\\t\"");
    expect(escaped.asString() ==
           "quote:\" slash:\\ solidus:/ newline:\n tab:\t");

    const std::string original = "a\"b\\c\nd\te\x01";
    const JsonValue value = JsonValue::makeString(original);
    const std::string dumped = value.dump(0);
    expect(dumped.find("\\\"") != std::string::npos);
    expect(dumped.find("\\\\") != std::string::npos);
    expect(dumped.find("\\n") != std::string::npos);
    expect(dumped.find("\\t") != std::string::npos);
    expect(dumped.find("\\u0001") != std::string::npos);
    expect(parseOrAbort(dumped).asString() == original);
}

void testUnicode() {
    const JsonValue latin = parseOrAbort("\"caf\\u00e9\"");
    expect(latin.asString() == "caf\xc3\xa9");

    const JsonValue emoji = parseOrAbort("\"\\ud83d\\ude00\"");
    expect(emoji.asString() == "\xf0\x9f\x98\x80");

    const JsonValue lone = parseOrAbort("\"\\ud83d\"");
    expect(lone.asString() == "\xef\xbf\xbd");
}

void testRejectsInvalidInput() {
    expectRejected("");
    expectRejected("   ");
    expectRejected("{");
    expectRejected("[1,]");
    expectRejected("{\"a\":}");
    expectRejected("{a:1}");
    expectRejected("\"unterminated");
    expectRejected("\"bad \\q escape\"");
    expectRejected("tru");
    expectRejected("01 trailing");
    expectRejected("1 2");
    expectRejected("\"control \x01\"");
}

void testRejectsDuplicateKeys() {
    expectRejected("{\"a\":1,\"a\":2}");
    expectRejected("{\"a\":1,\"b\":{\"c\":1,\"c\":1}}");
}

void testDepthLimit() {
    std::string deep;
    for (int index = 0; index < 70; ++index) {
        deep.push_back('[');
    }
    for (int index = 0; index < 70; ++index) {
        deep.push_back(']');
    }
    expectRejected(deep);
}

void testNumberSemantics() {
    expect(parseOrAbort("3").asInt() == 3);
    expect(parseOrAbort("1e3").asInt() == 1000);
    expect(!parseOrAbort("1.5").asInt().has_value());
    expect(!parseOrAbort("true").asNumber().has_value());
    expect(!parseOrAbort("\"3\"").asInt().has_value());
    expect(!parseOrAbort("null").asBool().has_value());
}

void testDumpFormatting() {
    JsonValue object = JsonValue::makeObject();
    object["b"] = JsonValue::makeNumber(2);
    object["a"] = JsonValue::makeNumber(1);
    expect(object.dump(0) == "{\"a\":1,\"b\":2}");

    JsonValue array = JsonValue::makeArray();
    array.push(JsonValue::makeBool(true));
    array.push(JsonValue::makeString("x"));
    expect(array.dump(0) == "[true,\"x\"]");

    expect(JsonValue::makeObject().dump(0) == "{}");
    expect(JsonValue::makeArray().dump(0) == "[]");
    expect(JsonValue{}.dump(0) == "null");
    expect(JsonValue::makeNumber(0.1).dump(0) == "0.1");
    expect(JsonValue::makeNumber(1.0).dump(0) == "1");

    const std::string pretty = object.dump(2);
    expect(pretty.find('\n') != std::string::npos);
    expect(parseOrAbort(pretty).dump(0) == object.dump(0));
}

void testRoundTrip() {
    const std::string text =
        "{\"z\":[true,false,null],\"n\":-3.25,\"s\":\"line\\nbreak\"}";
    const JsonValue first = parseOrAbort(text);
    const std::string dumped = first.dump(2);
    const JsonValue second = parseOrAbort(dumped);
    expect(first.dump(0) == second.dump(0));
    expect(first.type() == JsonType::Object);
}

}  // namespace

int main() {
    testScalars();
    testObjectAndArray();
    testStringEscapes();
    testUnicode();
    testRejectsInvalidInput();
    testRejectsDuplicateKeys();
    testDepthLimit();
    testNumberSemantics();
    testDumpFormatting();
    testRoundTrip();
    return 0;
}
