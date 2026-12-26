#include "Mcp/Tool.h"

namespace HarmonyMcp {

namespace {

bool IsValidToolName(const String& name) {
    const size_t length = name.Length();
    if (length < 1 || length > 64) {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        const char character = name[i];
        const bool allowed = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
                             character == '_';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

}  // namespace

ToolResult::ToolResult() : content(JsonValue::NewArray()), errorFlag(false) {}

ToolResult ToolResult::Success(const String& text) {
    ToolResult result;
    result.AddText(text);
    return result;
}

ToolResult ToolResult::SuccessWithData(const JsonValue& data) {
    ToolResult result;
    // The same data appears as both text and structured content on the wire.
    const String text = data.SerializeWithin(32 * 1024 * 1024, true);
    if (text.IsEmpty()) {
        return Failure("The result is too large. Narrow the request or save the output to a file.");
    }
    result.AddText(text);
    result.SetData(data);
    return result;
}

ToolResult ToolResult::Failure(const String& message) {
    ToolResult result;
    result.AddText(message);
    result.errorFlag = true;
    return result;
}

void ToolResult::AddText(const String& text) {
    JsonValue item(JsonValue::NewObject());
    item.SetText("type", String("text"));
    item.SetText("text", text);
    content.Push(Move(item));
}

void ToolResult::AddImage(const String& base64Data, const String& mimeType) {
    JsonValue item(JsonValue::NewObject());
    item.SetText("type", String("image"));
    item.SetText("data", base64Data);
    item.SetText("mimeType", mimeType);
    content.Push(Move(item));
}

void ToolResult::SetData(const JsonValue& data) {
    structuredData = data;
}

bool ToolResult::IsError() const noexcept {
    return errorFlag;
}

const JsonValue& ToolResult::Content() const noexcept {
    return content;
}

JsonValue ToolResult::ToJson() const {
    JsonValue result(JsonValue::NewObject());
    result.Set("content", content);
    if (structuredData.IsObject()) {
        result.Set("structuredContent", structuredData);
    }
    result.SetBoolean("isError", errorFlag);
    return result;
}

bool ToolRegistry::Add(OwnedPointer<Tool> tool) {
    if (!tool) {
        return false;
    }
    ToolDescription description = tool->Describe();
    if (!IsValidToolName(description.name)) {
        return false;
    }
    if (Find(description.name) != nullptr) {
        return false;
    }
    if (!description.inputSchema.IsObject()) {
        description.inputSchema = JsonValue::NewObject();
        description.inputSchema.SetText("type", String("object"));
    }
    Entry entry;
    entry.name = description.name;
    entry.description = Move(description);
    entry.tool = Move(tool);
    entries.Push(Move(entry));
    return true;
}

Tool* ToolRegistry::Find(const String& name) const noexcept {
    for (size_t i = 0; i < entries.Count(); ++i) {
        if (entries[i].name == name) {
            return entries[i].tool.Get();
        }
    }
    return nullptr;
}

const JsonValue* ToolRegistry::FindInputSchema(const String& name) const noexcept {
    for (size_t i = 0; i < entries.Count(); ++i) {
        if (entries[i].name == name) {
            return &entries[i].description.inputSchema;
        }
    }
    return nullptr;
}

size_t ToolRegistry::Count() const noexcept {
    return entries.Count();
}

JsonValue ToolRegistry::ListJson() const {
    JsonValue result(JsonValue::NewArray());
    for (size_t i = 0; i < entries.Count(); ++i) {
        const ToolDescription& description = entries[i].description;
        JsonValue item(JsonValue::NewObject());
        item.SetText("name", description.name);
        if (!description.title.IsEmpty()) {
            item.SetText("title", description.title);
        }
        item.SetText("description", description.description);
        item.Set("inputSchema", description.inputSchema);
        JsonValue annotations(JsonValue::NewObject());
        annotations.SetBoolean("readOnlyHint", description.readOnly);
        annotations.SetBoolean("destructiveHint", description.destructive);
        annotations.SetBoolean("idempotentHint", description.idempotent);
        annotations.SetBoolean("openWorldHint", description.openWorld);
        item.Set("annotations", Move(annotations));
        result.Push(Move(item));
    }
    return result;
}

}  // namespace HarmonyMcp
