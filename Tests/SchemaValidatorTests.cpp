#include "TestFramework.h"

#include "Core/Json.h"
#include "Core/String.h"
#include "Mcp/SchemaValidator.h"

namespace HarmonyMcp {

namespace {

bool Accepts(const char* schemaText, const char* valueText, String& problem) {
    JsonValue schema;
    JsonParseError schemaError;
    if (!ParseJson(String(schemaText), schema, schemaError)) {
        problem = String("test input is invalid");
        return false;
    }
    JsonValue value;
    JsonParseError valueError;
    if (!ParseJson(String(valueText), value, valueError)) {
        problem = String("test input is invalid");
        return false;
    }
    return ValidateJson(schema, value, problem);
}

}  // namespace

TEST_CASE(SchemaTypes) {
    String problem;
    CHECK(Accepts("{\"type\":\"string\"}", "\"a\"", problem));
    CHECK(!Accepts("{\"type\":\"string\"}", "1", problem));
    CHECK_TEXT(problem.Data(), "arguments must be of type string");
    CHECK(Accepts("{\"type\":\"integer\"}", "3", problem));
    CHECK(Accepts("{\"type\":\"integer\"}", "3.0", problem));
    CHECK(!Accepts("{\"type\":\"integer\"}", "3.5", problem));
    CHECK(Accepts("{\"type\":\"number\"}", "3", problem));
    CHECK(Accepts("{\"type\":\"number\"}", "3.5", problem));
    CHECK(Accepts("{\"type\":[\"string\",\"null\"]}", "null", problem));
    CHECK(!Accepts("{\"type\":[\"string\",\"null\"]}", "true", problem));
    CHECK_TEXT(problem.Data(), "arguments must be of type string or null");
}

TEST_CASE(SchemaRequiredAndUnknown) {
    const char* schema = "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},"
                         "\"required\":[\"name\"],\"additionalProperties\":false}";
    String problem;
    CHECK(!Accepts(schema, "{}", problem));
    CHECK_TEXT(problem.Data(), "arguments.name is required");
    CHECK(!Accepts(schema, "{\"name\":\"a\",\"x\":1}", problem));
    CHECK_TEXT(problem.Data(), "arguments.x is not a known parameter");
    CHECK(!Accepts(schema, "{\"name\":1}", problem));
    CHECK_TEXT(problem.Data(), "arguments.name must be of type string");
    CHECK(Accepts(schema, "{\"name\":\"a\"}", problem));
}

TEST_CASE(SchemaEnum) {
    String problem;
    CHECK(Accepts("{\"enum\":[\"phone\",\"2in1\"]}", "\"2in1\"", problem));
    CHECK(!Accepts("{\"enum\":[\"phone\",\"2in1\"]}", "\"tv\"", problem));
    CHECK_TEXT(problem.Data(), "arguments must be one of [\"phone\",\"2in1\"]");
}

TEST_CASE(SchemaNumberRange) {
    const char* schema = "{\"type\":\"integer\",\"minimum\":1,\"maximum\":5}";
    String problem;
    CHECK(Accepts(schema, "1", problem));
    CHECK(Accepts(schema, "5", problem));
    CHECK(!Accepts(schema, "0", problem));
    CHECK_TEXT(problem.Data(), "arguments must be at least 1");
    CHECK(!Accepts(schema, "6", problem));
    CHECK_TEXT(problem.Data(), "arguments must be at most 5");
}

TEST_CASE(SchemaTextLength) {
    const char* schema = "{\"type\":\"string\",\"minLength\":1,\"maxLength\":2}";
    String problem;
    CHECK(!Accepts(schema, "\"\"", problem));
    CHECK(Accepts(schema, "\"\xE9\xB8\xBF\xE8\x92\x99\"", problem));
    CHECK(!Accepts(schema, "\"abc\"", problem));
}

TEST_CASE(SchemaArrayItems) {
    const char* schema = "{\"type\":\"array\",\"minItems\":1,\"items\":{\"type\":\"string\"}}";
    String problem;
    CHECK(!Accepts(schema, "[]", problem));
    CHECK_TEXT(problem.Data(), "arguments must have at least 1 items");
    CHECK(!Accepts(schema, "[\"a\",2]", problem));
    CHECK_TEXT(problem.Data(), "arguments[1] must be of type string");
}

TEST_CASE(SchemaIgnoresUnknownKeywords) {
    String problem;
    CHECK(Accepts("{\"type\":\"string\",\"format\":\"uri\"}", "\"x\"", problem));
    CHECK(Accepts("true", "1", problem));
}

}  // namespace HarmonyMcp
