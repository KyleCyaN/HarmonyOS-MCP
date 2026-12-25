#include "TestFramework.h"

#include <string.h>

#include "Core/Json5.h"
#include "Core/String.h"

namespace HarmonyMcp {

namespace {

String Convert(const char* text) {
    JsonValue value;
    JsonParseError error;
    if (!ParseJson5(String(text, strlen(text)), value, error)) {
        return String("error: ") + error.message;
    }
    return value.Serialize();
}

}  // namespace

TEST_CASE(Json5ProjectFile) {
    const char* input =
        "{ // c\n"
        "  app: {\n"
        "    'products': [\n"
        "      { name: \"default\", },\n"
        "    ],\n"
        "  },\n"
        "  /* x */ \"n\": 0x1F,\n"
        "}";
    CHECK_TEXT(Convert(input).Data(), "{\"app\":{\"products\":[{\"name\":\"default\"}]},\"n\":31}");
}

TEST_CASE(Json5AcceptsJson) {
    CHECK_TEXT(Convert("{\"a\":[1,2.5,true,null,\"x\"]}").Data(), "{\"a\":[1,2.5,true,null,\"x\"]}");
}

TEST_CASE(Json5Texts) {
    CHECK_TEXT(Convert("'it\\'s'").Data(), "\"it's\"");
    CHECK_TEXT(Convert("\"a\\\nb\"").Data(), "\"ab\"");
    CHECK_TEXT(Convert("'\\x41\\u00e9'").Data(), "\"\x41\xC3\xA9\"");
    CHECK_TEXT(Convert("'a\nb'").Data(), "error: line end in string");
}

TEST_CASE(Json5Numbers) {
    CHECK_TEXT(Convert("+5").Data(), "5");
    CHECK_TEXT(Convert(".5").Data(), "0.5");
    CHECK_TEXT(Convert("-0x10").Data(), "-16");

    JsonValue trailingPoint;
    JsonParseError error;
    REQUIRE(ParseJson5(String("5."), trailingPoint, error));
    CHECK(trailingPoint.AsDouble() == 5.0);

    CHECK_TEXT(Convert("01").Data(), "error: invalid number");
    CHECK_TEXT(Convert("1a").Data(), "error: invalid number");
    CHECK_TEXT(Convert("+").Data(), "error: invalid number");
    CHECK_TEXT(Convert(".").Data(), "error: invalid number");
    CHECK_TEXT(Convert("Infinity").Data(), "error: number is not supported");
    CHECK_TEXT(Convert("-Infinity").Data(), "error: number is not supported");
    CHECK_TEXT(Convert("1e999").Data(), "error: invalid number");
    CHECK(!Convert("1e-400").StartsWith(String("error")));
}

TEST_CASE(Json5Errors) {
    CHECK_TEXT(Convert("").Data(), "error: unexpected end of input");
    CHECK_TEXT(Convert("{a 1}").Data(), "error: expected ':'");
    CHECK_TEXT(Convert("{,}").Data(), "error: expected member name");
    CHECK_TEXT(Convert("[,]").Data(), "error: unexpected character");
    CHECK_TEXT(Convert("[1 2]").Data(), "error: expected ',' or ']'");
    CHECK_TEXT(Convert("/* x").Data(), "error: unfinished comment");
    CHECK_TEXT(Convert("1 2").Data(), "error: trailing characters after value");

    String deep;
    for (int i = 0; i < 200; ++i) {
        deep.AppendCharacter('[');
    }
    CHECK_TEXT(Convert(deep.Data()).Data(), "error: nesting too deep");
}

TEST_CASE(Json5ByteOrderMark) {
    CHECK_TEXT(Convert("\xEF\xBB\xBF{}").Data(), "{}");
}

}  // namespace HarmonyMcp
