#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

struct Configuration;
class JobManager;

struct ToolDescription {
    String name;
    String title;
    String description;
    JsonValue inputSchema;          // JSON Schema object with "type":"object"
    bool readOnly = false;
    bool destructive = false;
    bool idempotent = false;
    bool openWorld = false;
};

class ToolResult {
public:
    ToolResult();                                             // no content, not an error
    static ToolResult Success(const String& text);
    static ToolResult SuccessWithData(const JsonValue& data); // data must be an object; text content is data.SerializePretty()
    static ToolResult Failure(const String& message);
    void AddText(const String& text);
    void AddImage(const String& base64Data, const String& mimeType);
    void SetData(const JsonValue& data);                      // structuredContent
    bool IsError() const noexcept;
    const JsonValue& Content() const noexcept;                // the content array
    JsonValue ToJson() const;
private:
    JsonValue content;
    JsonValue structuredData;
    bool errorFlag;
};

struct ToolContext {
    const Configuration* configuration = nullptr;
    JobManager* jobs = nullptr;
    const Event* cancellation = nullptr;                      // signaled when the client cancels the call
};

class Tool {
public:
    virtual ~Tool() = default;
    virtual ToolDescription Describe() const = 0;
    // May run on several threads at the same time. Must return soon after context.cancellation is signaled.
    virtual ToolResult Execute(const JsonValue& arguments, const ToolContext& context) = 0;
};

class ToolRegistry {
public:
    ToolRegistry() = default;
    ToolRegistry(const ToolRegistry&) = delete;
    ToolRegistry& operator=(const ToolRegistry&) = delete;
    bool Add(OwnedPointer<Tool> tool);                        // false for null, an invalid name or a duplicate name
    Tool* Find(const String& name) const noexcept;            // nullptr when unknown
    const JsonValue* FindInputSchema(const String& name) const noexcept;
    size_t Count() const noexcept;
    JsonValue ListJson() const;                               // array in the order of Add
private:
    struct Entry {
        String name;
        ToolDescription description;
        OwnedPointer<Tool> tool;
    };
    Array<Entry> entries;
};

}  // namespace HarmonyMcp
