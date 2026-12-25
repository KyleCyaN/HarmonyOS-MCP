#include "TestFramework.h"

#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

namespace {

class NamedTool : public Tool {
public:
    explicit NamedTool(const String& initialName) : toolName(initialName) {}

    ToolDescription Describe() const override {
        ToolDescription description;
        description.name = toolName;
        description.title = String("Title");
        description.description = String("Description");
        description.readOnly = true;
        return description;
    }

    ToolResult Execute(const JsonValue&, const ToolContext&) override {
        return ToolResult::Success(String("done"));
    }

private:
    String toolName;
};

JsonValue ParseText(const char* text) {
    JsonValue value;
    JsonParseError error;
    ParseJson(String(text), value, error);
    return value;
}

}  // namespace

TEST_CASE(ToolResultSuccessJson) {
    CHECK_TEXT(ToolResult::Success(String("hi")).ToJson().Serialize().Data(),
        "{\"content\":[{\"type\":\"text\",\"text\":\"hi\"}],\"isError\":false}");
}

TEST_CASE(ToolResultFailureJson) {
    ToolResult result = ToolResult::Failure(String("bad"));
    CHECK(result.IsError());
    CHECK_TEXT(result.ToJson().Serialize().Data(),
        "{\"content\":[{\"type\":\"text\",\"text\":\"bad\"}],\"isError\":true}");
}

TEST_CASE(ToolResultDataJson) {
    JsonValue data = ParseText("{\"a\":1}");
    ToolResult result = ToolResult::SuccessWithData(data);
    JsonValue json = result.ToJson();
    const JsonValue* structured = json.Find(String("structuredContent"));
    REQUIRE(structured != nullptr);
    CHECK_TEXT(structured->Serialize().Data(), "{\"a\":1}");
    const JsonValue* content = json.Find(String("content"));
    REQUIRE(content != nullptr);
    CHECK_INTEGER(content->Count(), 1);
    CHECK_TEXT(content->ItemAt(0).GetText(String("text")).Data(), data.SerializePretty().Data());
}

TEST_CASE(ToolResultImageJson) {
    ToolResult result;
    result.AddImage(String("QUJD"), String("image/png"));
    CHECK_TEXT(result.Content().Serialize().Data(),
        "[{\"type\":\"image\",\"data\":\"QUJD\",\"mimeType\":\"image/png\"}]");
}

TEST_CASE(RegistryKeepsOrder) {
    ToolRegistry registry;
    OwnedPointer<Tool> betaTool(new NamedTool(String("beta")));
    OwnedPointer<Tool> alphaTool(new NamedTool(String("alpha")));
    CHECK(registry.Add(Move(betaTool)));
    CHECK(registry.Add(Move(alphaTool)));
    CHECK_INTEGER(registry.Count(), 2);
    JsonValue list = registry.ListJson();
    REQUIRE(list.Count() == 2);
    CHECK_TEXT(list.ItemAt(0).GetText(String("name")).Data(), "beta");
    CHECK_TEXT(list.ItemAt(1).GetText(String("name")).Data(), "alpha");
    const JsonValue* annotations = list.ItemAt(0).Find(String("annotations"));
    REQUIRE(annotations != nullptr);
    CHECK(annotations->GetBoolean(String("readOnlyHint"), false));
    const JsonValue* inputSchema = list.ItemAt(0).Find(String("inputSchema"));
    REQUIRE(inputSchema != nullptr);
    CHECK_TEXT(inputSchema->Serialize().Data(), "{\"type\":\"object\"}");
}

TEST_CASE(RegistryRejectsBadNames) {
    ToolRegistry registry;
    OwnedPointer<Tool> emptyTool(new NamedTool(String("")));
    OwnedPointer<Tool> upperTool(new NamedTool(String("Upper")));
    OwnedPointer<Tool> spaceTool(new NamedTool(String("with space")));
    OwnedPointer<Tool> dupTool(new NamedTool(String("ok")));
    OwnedPointer<Tool> dupTool2(new NamedTool(String("ok")));
    OwnedPointer<Tool> nullTool;
    CHECK(!registry.Add(Move(emptyTool)));
    CHECK(!registry.Add(Move(upperTool)));
    CHECK(!registry.Add(Move(spaceTool)));
    CHECK(registry.Add(Move(dupTool)));
    CHECK(!registry.Add(Move(dupTool2)));
    CHECK(!registry.Add(Move(nullTool)));
    CHECK_INTEGER(registry.Count(), 1);
}

TEST_CASE(RegistryFind) {
    ToolRegistry registry;
    OwnedPointer<Tool> knownTool(new NamedTool(String("alpha")));
    CHECK(registry.Add(Move(knownTool)));
    CHECK(registry.Find(String("alpha")) != nullptr);
    CHECK(registry.Find(String("missing")) == nullptr);
    CHECK(registry.FindInputSchema(String("alpha")) != nullptr);
}

}  // namespace HarmonyMcp
