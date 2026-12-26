#include "TestFramework.h"

#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

TEST_CASE(JsonRoundTripsCompactText) {
    const String input("{\"a\":1,\"b\":[true,false,null],\"c\":{\"d\":\"x\"},\"e\":1.5}");
    JsonValue value;
    JsonParseError error;
    REQUIRE(ParseJson(input, value, error));
    CHECK_TEXT(value.Serialize().Data(), "{\"a\":1,\"b\":[true,false,null],\"c\":{\"d\":\"x\"},\"e\":1.5}");
}

TEST_CASE(JsonPrettyOutput) {
    JsonValue value;
    JsonParseError error;
    REQUIRE(ParseJson(String("{\"a\":1,\"b\":[]}"), value, error));
    CHECK_TEXT(value.SerializePretty().Data(), "{\n  \"a\": 1,\n  \"b\": []\n}");
}

TEST_CASE(JsonIntegerLimits) {
    JsonValue positive;
    JsonParseError error;
    REQUIRE(ParseJson(String("9223372036854775807"), positive, error));
    CHECK(positive.IsInteger());
    CHECK(positive.AsInteger() == 9223372036854775807LL);
    CHECK_TEXT(positive.Serialize().Data(), "9223372036854775807");

    JsonValue negative;
    REQUIRE(ParseJson(String("-9223372036854775808"), negative, error));
    CHECK(negative.IsInteger());
    CHECK(negative.AsInteger() == (-9223372036854775807LL - 1));
    CHECK_TEXT(negative.Serialize().Data(), "-9223372036854775808");

    JsonValue overflow;
    REQUIRE(ParseJson(String("9223372036854775808"), overflow, error));
    CHECK(!overflow.IsInteger());
    CHECK(overflow.Kind() == JsonKind::Double);

    JsonValue zero;
    REQUIRE(ParseJson(String("-0"), zero, error));
    CHECK(zero.IsInteger());
    CHECK(zero.AsInteger() == 0);
}

TEST_CASE(JsonDoubleFormatting) {
    JsonValue tenth;
    JsonParseError error;
    REQUIRE(ParseJson(String("0.1"), tenth, error));
    CHECK(tenth.Kind() == JsonKind::Double);
    CHECK_TEXT(tenth.Serialize().Data(), "0.1");

    JsonValue one(JsonValue::FromDouble(1.0));
    CHECK_TEXT(one.Serialize().Data(), "1.0");

    JsonValue huge;
    REQUIRE(ParseJson(String("1e300"), huge, error));
    String serializedHuge = huge.Serialize();
    JsonValue reparsed;
    REQUIRE(ParseJson(serializedHuge, reparsed, error));
    CHECK(reparsed.AsDouble() == 1e300);
}

TEST_CASE(JsonEscapes) {
    JsonValue value;
    JsonParseError error;
    REQUIRE(ParseJson(String("\"\\u00e9\\ud83d\\ude00\\n\\\"\\\\\\/\""), value, error));
    CHECK(value.IsText());
    const char* expected = "\xC3\xA9\xF0\x9F\x98\x80\n\"\\/";
    CHECK_TEXT(value.AsText().Data(), expected);
    CHECK_TEXT(value.Serialize().Data(), "\"\xC3\xA9\xF0\x9F\x98\x80\\n\\\"\\\\/\"");
}

TEST_CASE(JsonLoneSurrogateBecomesReplacement) {
    JsonValue value;
    JsonParseError error;
    REQUIRE(ParseJson(String("\"\\ud800x\""), value, error));
    CHECK_TEXT(value.AsText().Data(), "\xEF\xBF\xBDx");
}

TEST_CASE(JsonSerializeInvalidUtf8) {
    String text("a");
    text.AppendCharacter(static_cast<char>(0xFF));
    text.AppendCharacter('b');
    JsonValue value(JsonValue::FromText(text));
    CHECK_TEXT(value.Serialize().Data(), "\"a\xEF\xBF\xBD" "b\"");
}

TEST_CASE(JsonRejectsInvalidInput) {
    static const char* invalidInputs[] = {
        "",
        " ",
        "{",
        "[1,]",
        "{\"a\":1,}",
        "{\"a\" 1}",
        "{a:1}",
        "01",
        "1.",
        "-",
        "+1",
        ".5",
        "1e",
        "\"abc",
        "\"\\x\"",
        "\"\\u12g4\"",
        "tru",
        "nul",
        "1 2",
        "[1 2]",
        "\"a\nb\""
    };
    const size_t count = sizeof(invalidInputs) / sizeof(invalidInputs[0]);
    for (size_t i = 0; i < count; ++i) {
        JsonValue output(JsonValue::FromInteger(42));
        JsonParseError error;
        CHECK(!ParseJson(String(invalidInputs[i]), output, error));
        CHECK(output.IsNull());
        CHECK(!error.message.IsEmpty());
    }
}

TEST_CASE(JsonRejectsMalformedUtf8AndLimitsDecodedValues) {
    JsonValue value;
    JsonParseError error;
    CHECK(!ParseJson("\"\xff\"", value, error));
    CHECK_INTEGER(error.byteOffset, 1);
    CHECK(!ParseJson("{\"\xc0\x80\":1}", value, error));
    CHECK(!ParseJson("\"\xe2\x82\"", value, error));
    CHECK(ParseJson("\"\xe4\xb8\xad\"", value, error));
    const JsonParseLimits limits{4, 2, true};
    CHECK(ParseJson(R"({"a":[1],"b":2})", value, error, limits));
    CHECK(!ParseJson("[1,2,3,4]", value, error, limits));
    CHECK_TEXT(error.message.Data(), "too many JSON values");
    CHECK(value.IsNull());
    CHECK(!ParseJson(R"({"a":1,"a":2,"a":3})", value, error, limits));
    CHECK_TEXT(error.message.Data(), "too many JSON object members");
    CHECK(ParseJson(R"({"a":{"b":1,"c":2}})", value, error, limits));
    CHECK(!ParseJson(R"("\ud800")", value, error, limits));
    CHECK(!ParseJson(R"("\udc00")", value, error, limits));
    CHECK(ParseJson(R"("\ufffd\ud83d\ude00")", value, error, limits));
    CHECK_TEXT(value.AsText().Data(), "\xef\xbf\xbd\xf0\x9f\x98\x80");
}

TEST_CASE(JsonErrorOffset) {
    JsonValue value;
    JsonParseError error;
    CHECK(!ParseJson(String("[1 2]"), value, error));
    CHECK_TEXT(error.message.Data(), "expected ',' or ']'");
    CHECK(error.byteOffset == 3);
}

TEST_CASE(JsonDepthLimit) {
    String accepted;
    for (int depth = 0; depth < 128; ++depth) {
        accepted.AppendCharacter('[');
    }
    for (int depth = 0; depth < 128; ++depth) {
        accepted.AppendCharacter(']');
    }
    JsonValue acceptedValue;
    JsonParseError error;
    CHECK(ParseJson(accepted, acceptedValue, error));

    String rejected;
    for (int depth = 0; depth < 129; ++depth) {
        rejected.AppendCharacter('[');
    }
    for (int depth = 0; depth < 129; ++depth) {
        rejected.AppendCharacter(']');
    }
    JsonValue rejectedValue;
    CHECK(!ParseJson(rejected, rejectedValue, error));
    CHECK(rejectedValue.IsNull());
    CHECK_TEXT(error.message.Data(), "nesting too deep");
}

TEST_CASE(JsonDuplicateNamesLastWins) {
    JsonValue value;
    JsonParseError error;
    REQUIRE(ParseJson(String("{\"a\":1,\"a\":2}"), value, error));
    CHECK(value.Count() == 1);
    CHECK(value.GetInteger("a") == 2);
}

TEST_CASE(JsonSetReplacesInPlace) {
    JsonValue value(JsonValue::NewObject());
    value.SetInteger("a", 1);
    value.SetInteger("b", 2);
    value.SetInteger("c", 3);
    value.SetInteger("b", 20);
    CHECK(value.Count() == 3);
    CHECK_TEXT(value.MemberAt(0).name.Data(), "a");
    CHECK_TEXT(value.MemberAt(1).name.Data(), "b");
    CHECK_TEXT(value.MemberAt(2).name.Data(), "c");
    CHECK(value.MemberAt(1).value.AsInteger() == 20);
}

TEST_CASE(JsonPushSelfIsSafe) {
    JsonValue value;
    JsonParseError error;
    REQUIRE(ParseJson(String("[1]"), value, error));
    value.Push(value);
    CHECK_TEXT(value.Serialize().Data(), "[1,[1]]");
}

TEST_CASE(JsonMoveLeavesNull) {
    JsonValue value(JsonValue::FromText(String("hello")));
    JsonValue moved(Move(value));
    CHECK(value.IsNull());
    CHECK(value.Count() == 0);
    CHECK(moved.IsText());
    CHECK_TEXT(moved.AsText().Data(), "hello");

    JsonValue target(JsonValue::FromInteger(5));
    target = Move(moved);
    CHECK(moved.IsNull());
    CHECK(moved.AsText().IsEmpty());
    CHECK(target.IsText());
    CHECK_TEXT(target.Serialize().Data(), "\"hello\"");
}

TEST_CASE(JsonTypedGetters) {
    JsonValue value(JsonValue::NewObject());
    value.SetText("text", String("value"));
    value.SetInteger("number", 42);
    value.SetBoolean("flag", true);
    value.Set("wrong", JsonValue::FromInteger(7));

    CHECK_TEXT(value.GetText("text", String("fallback")).Data(), "value");
    CHECK_TEXT(value.GetText("missing", String("fallback")).Data(), "fallback");
    CHECK_TEXT(value.GetText("wrong", String("fallback")).Data(), "fallback");
    CHECK(value.GetInteger("number", 9) == 42);
    CHECK(value.GetInteger("missing", 9) == 9);
    CHECK(value.GetInteger("wrong", 9) == 7);
    CHECK(value.GetInteger("text", 9) == 9);
    CHECK(value.GetBoolean("flag", false));
    CHECK(!value.GetBoolean("missing", false));
    CHECK(value.GetBoolean("missing", true));
    CHECK(!value.GetBoolean("wrong", false));

    CHECK(value.ItemAt(100).Count() == 0);
    CHECK(value.ItemAt(100).IsNull());
    CHECK(value.Find("missing") == nullptr);
    CHECK(value.Find("text") != nullptr);
}

}  // namespace HarmonyMcp
