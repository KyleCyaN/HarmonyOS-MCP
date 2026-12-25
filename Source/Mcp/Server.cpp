#include "Mcp/Server.h"

#include "Mcp/SchemaValidator.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const modernVersion = "2026-07-28";
const char* const legacyVersions[] = { "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };
const char* const versionKey = "io.modelcontextprotocol/protocolVersion";
const char* const capabilitiesKey = "io.modelcontextprotocol/clientCapabilities";
const char* const serverInfoKey = "io.modelcontextprotocol/serverInfo";

bool SameIdentifier(const JsonValue& left, const JsonValue& right) {
    if (left.Kind() != right.Kind()) {
        return false;
    }
    return left.Serialize() == right.Serialize();
}

bool IsLegacyVersion(const String& version) {
    for (const char* legacyVersion : legacyVersions) {
        if (version == String(legacyVersion)) {
            return true;
        }
    }
    return false;
}

JsonValue SupportedVersions() {
    JsonValue versions = JsonValue::NewArray();
    versions.Push(JsonValue::FromText(String(modernVersion)));
    return versions;
}

}  // namespace

struct Server::CallRecord {
    Server* server = nullptr;
    JsonValue identifier;
    JsonValue arguments;
    Tool* tool = nullptr;
    bool modern = false;
    bool cancelled = false;    // guarded by Server::mutex
    bool done = false;         // guarded by Server::mutex
    Event cancellation;
    Thread thread;             // last member: destroyed (joined) first
};

Server::Server(const ServerOptions& serverOptions, const ToolRegistry& toolRegistry, const ToolContext& toolContext, MessageSink& messageSink)
    : options(serverOptions), registry(toolRegistry), baseContext(toolContext), sink(messageSink), legacySession(false) {
}

Server::~Server() {
    CancelAll();
    calls.Clear();
}

void Server::ProcessMessage(const String& line) {
    RemoveFinishedCalls();
    String trimmed = line.Trim();
    if (trimmed.IsEmpty()) {
        return;
    }

    JsonValue message;
    JsonParseError parseError;
    if (!ParseJson(trimmed, message, parseError)) {
        WriteError(nullptr, -32700, "Parse error: " + parseError.message);
        return;
    }
    if (!message.IsObject()) {
        WriteError(nullptr, -32600, "Invalid request: a JSON object is required");
        return;
    }

    const JsonValue* identifier = message.Find("id");
    const JsonValue* validIdentifier = nullptr;
    if (identifier != nullptr && (identifier->IsText() || identifier->IsInteger())) {
        validIdentifier = identifier;
    }

    if (message.GetText("jsonrpc") != String("2.0")) {
        WriteError(validIdentifier, -32600, "Invalid request: jsonrpc must be 2.0");
        return;
    }

    const JsonValue* methodValue = message.Find("method");
    if (methodValue == nullptr || !methodValue->IsText()) {
        if (message.Find("result") != nullptr || message.Find("error") != nullptr) {
            return;
        }
        WriteError(validIdentifier, -32600, "Invalid request: method is missing");
        return;
    }
    String method = methodValue->AsText();

    const JsonValue* parameters = message.Find("params");
    const JsonValue noParameters = JsonValue::NewObject();
    const JsonValue* objectParameters = &noParameters;
    if (parameters != nullptr) {
        objectParameters = parameters;
    }

    if (identifier == nullptr) {
        if (objectParameters->IsObject()) {
            HandleNotification(method, *objectParameters);
        }
        return;
    }
    if (validIdentifier == nullptr) {
        WriteError(nullptr, -32600, "Invalid request: id must be a string or an integer");
        return;
    }
    if (!objectParameters->IsObject()) {
        WriteError(validIdentifier, -32602, "Invalid params: params must be an object");
        return;
    }
    HandleRequest(*validIdentifier, method, *objectParameters);
}

void Server::ReportOversizedMessage() {
    WriteError(nullptr, -32600, "Invalid request: the message is too long");
}

void Server::CancelAll() {
    MutexLock lock(mutex);
    for (size_t i = 0; i < calls.Count(); ++i) {
        CallRecord* record = calls[i].Get();
        if (!record->done) {
            record->cancelled = true;
            record->cancellation.Signal();
        }
    }
}

bool Server::WaitForIdle(uint32_t timeoutMilliseconds) {
    const ULONGLONG startTime = GetTickCount64();
    for (;;) {
        RemoveFinishedCalls();
        bool empty = false;
        {
            MutexLock lock(mutex);
            empty = calls.IsEmpty();
        }
        if (empty) {
            return true;
        }
        if (GetTickCount64() - startTime >= static_cast<ULONGLONG>(timeoutMilliseconds)) {
            return false;
        }
        Sleep(5);
    }
}

void Server::RunCall(void* rawRecord) {
    CallRecord* record = static_cast<CallRecord*>(rawRecord);
    ToolContext context = record->server->baseContext;
    context.cancellation = &record->cancellation;
    ToolResult toolResult = record->tool->Execute(record->arguments, context);
    JsonValue result = toolResult.ToJson();
    record->server->FinishResult(result, record->modern);

    JsonValue response = JsonValue::NewObject();
    response.SetText("jsonrpc", "2.0");
    response.Set("id", record->identifier);
    response.Set("result", result);
    String line = response.Serialize();

    Server* server = record->server;
    MutexLock lock(server->mutex);
    if (!record->cancelled) {
        server->sink.WriteLine(line);
    }
    record->done = true;
}

void Server::HandleNotification(const String& method, const JsonValue& parameters) {
    if (method != String("notifications/cancelled")) {
        return;
    }
    const JsonValue* requestId = parameters.Find("requestId");
    if (requestId == nullptr) {
        return;
    }
    MutexLock lock(mutex);
    for (size_t i = 0; i < calls.Count(); ++i) {
        CallRecord* record = calls[i].Get();
        if (!record->done && SameIdentifier(record->identifier, *requestId)) {
            record->cancelled = true;
            record->cancellation.Signal();
        }
    }
}

void Server::HandleRequest(const JsonValue& identifier, const String& method, const JsonValue& parameters) {
    if (method == String("initialize")) {
        HandleInitialize(identifier, parameters);
        return;
    }

    const JsonValue* metaValue = parameters.Find("_meta");
    const JsonValue* versionValue = metaValue == nullptr ? nullptr : metaValue->Find(versionKey);
    const bool modern = versionValue != nullptr || !legacySession;

    if (modern) {
        if (versionValue == nullptr || !versionValue->IsText()) {
            WriteError(&identifier, -32602, "Invalid params: _meta must contain io.modelcontextprotocol/protocolVersion");
            return;
        }
        const String& requestedVersion = versionValue->AsText();
        if (requestedVersion != String(modernVersion)) {
            JsonValue data = JsonValue::NewObject();
            data.Set("supported", SupportedVersions());
            data.SetText("requested", requestedVersion);
            WriteError(&identifier, -32022, "Unsupported protocol version", &data);
            return;
        }
        const JsonValue* capabilitiesValue = metaValue->Find(capabilitiesKey);
        if (capabilitiesValue == nullptr || !capabilitiesValue->IsObject()) {
            WriteError(&identifier, -32602, "Invalid params: _meta must contain io.modelcontextprotocol/clientCapabilities");
            return;
        }
    }

    if (method == String("server/discover")) {
        if (!modern) {
            WriteError(&identifier, -32601, "Method not found: " + method);
            return;
        }
        JsonValue result = JsonValue::NewObject();
        result.Set("supportedVersions", SupportedVersions());
        JsonValue capabilities = JsonValue::NewObject();
        capabilities.Set("tools", JsonValue::NewObject());
        result.Set("capabilities", capabilities);
        if (!options.instructions.IsEmpty()) {
            result.SetText("instructions", options.instructions);
        }
        result.SetInteger("ttlMs", 3600000);
        result.SetText("cacheScope", "public");
        WriteResult(identifier, result, modern);
        return;
    }

    if (method == String("ping")) {
        if (modern) {
            WriteError(&identifier, -32601, "Method not found: " + method);
            return;
        }
        JsonValue result = JsonValue::NewObject();
        WriteResult(identifier, result, modern);
        return;
    }

    if (method == String("tools/list")) {
        if (parameters.Find("cursor") != nullptr) {
            WriteError(&identifier, -32602, "Invalid params: unknown cursor");
            return;
        }
        JsonValue result = JsonValue::NewObject();
        result.Set("tools", registry.ListJson());
        if (modern) {
            result.SetInteger("ttlMs", 300000);
            result.SetText("cacheScope", "public");
        }
        WriteResult(identifier, result, modern);
        return;
    }

    if (method == String("tools/call")) {
        HandleToolCall(identifier, parameters, modern);
        return;
    }

    WriteError(&identifier, -32601, "Method not found: " + method);
}

void Server::HandleInitialize(const JsonValue& identifier, const JsonValue& parameters) {
    legacySession = true;
    String protocolVersion = "2025-11-25";
    const String requestedVersion = parameters.GetText("protocolVersion");
    if (IsLegacyVersion(requestedVersion)) {
        protocolVersion = requestedVersion;
    }

    JsonValue result = JsonValue::NewObject();
    result.SetText("protocolVersion", protocolVersion);
    JsonValue capabilities = JsonValue::NewObject();
    JsonValue tools = JsonValue::NewObject();
    tools.SetBoolean("listChanged", false);
    capabilities.Set("tools", tools);
    result.Set("capabilities", capabilities);
    JsonValue serverInfo = JsonValue::NewObject();
    serverInfo.SetText("name", options.name);
    if (!options.title.IsEmpty()) {
        serverInfo.SetText("title", options.title);
    }
    serverInfo.SetText("version", options.version);
    result.Set("serverInfo", serverInfo);
    if (!options.instructions.IsEmpty()) {
        result.SetText("instructions", options.instructions);
    }
    WriteResult(identifier, result, false);
}

void Server::HandleToolCall(const JsonValue& identifier, const JsonValue& parameters, bool modern) {
    const JsonValue* nameValue = parameters.Find("name");
    if (nameValue == nullptr || !nameValue->IsText()) {
        WriteError(&identifier, -32602, "Invalid params: name is required");
        return;
    }
    const String& toolName = nameValue->AsText();
    Tool* tool = registry.Find(toolName);
    if (tool == nullptr) {
        WriteError(&identifier, -32602, "Unknown tool: " + toolName);
        return;
    }
    const JsonValue* argumentsValue = parameters.Find("arguments");
    JsonValue emptyArguments = JsonValue::NewObject();
    const JsonValue* arguments = &emptyArguments;
    if (argumentsValue != nullptr) {
        if (!argumentsValue->IsObject()) {
            WriteError(&identifier, -32602, "Invalid params: arguments must be an object");
            return;
        }
        arguments = argumentsValue;
    }

    String problem;
    if (!ValidateJson(*registry.FindInputSchema(toolName), *arguments, problem)) {
        JsonValue result = ToolResult::Failure("Invalid arguments: " + problem).ToJson();
        WriteResult(identifier, result, modern);
        return;
    }

    bool duplicate = false;
    bool tooMany = false;
    bool startFailed = false;
    {
        MutexLock lock(mutex);
        size_t activeCount = 0;
        for (size_t i = 0; i < calls.Count(); ++i) {
            CallRecord* record = calls[i].Get();
            if (!record->done) {
                ++activeCount;
                if (SameIdentifier(record->identifier, identifier)) {
                    duplicate = true;
                }
            }
        }
        tooMany = activeCount >= options.maximumConcurrentCalls;
        if (!duplicate && !tooMany) {
            CallRecord* record = new CallRecord();
            record->server = this;
            record->identifier = identifier;
            record->arguments = *arguments;
            record->tool = tool;
            record->modern = modern;
            if (record->thread.Start(RunCall, record)) {
                calls.Push(OwnedPointer<CallRecord>(record));
            } else {
                delete record;
                startFailed = true;
            }
        }
    }

    if (duplicate) {
        WriteError(&identifier, -32600, "Invalid request: id is already in use");
        return;
    }
    if (tooMany) {
        JsonValue result = ToolResult::Failure("Too many tool calls are running. Try again later.").ToJson();
        WriteResult(identifier, result, modern);
        return;
    }
    if (startFailed) {
        WriteError(&identifier, -32603, "Internal error: cannot start a worker thread");
    }
}

void Server::FinishResult(JsonValue& result, bool modern) const {
    if (!modern) {
        return;
    }
    result.SetText("resultType", "complete");
    JsonValue serverInfo = JsonValue::NewObject();
    serverInfo.SetText("name", options.name);
    serverInfo.SetText("version", options.version);
    JsonValue meta = JsonValue::NewObject();
    meta.Set(serverInfoKey, serverInfo);
    result.Set("_meta", meta);
}

void Server::WriteResult(const JsonValue& identifier, JsonValue& result, bool modern) {
    FinishResult(result, modern);
    JsonValue response = JsonValue::NewObject();
    response.SetText("jsonrpc", "2.0");
    response.Set("id", identifier);
    response.Set("result", result);
    WriteMessage(response);
}

void Server::WriteError(const JsonValue* identifier, int code, const String& message, const JsonValue* data) {
    JsonValue response = JsonValue::NewObject();
    response.SetText("jsonrpc", "2.0");
    if (identifier != nullptr) {
        response.Set("id", *identifier);
    } else if (legacySession) {
        response.Set("id", JsonValue());
    }
    JsonValue error = JsonValue::NewObject();
    error.SetInteger("code", code);
    error.SetText("message", message);
    if (data != nullptr) {
        error.Set("data", *data);
    }
    response.Set("error", error);
    WriteMessage(response);
}

void Server::WriteMessage(const JsonValue& message) {
    String line = message.Serialize();
    MutexLock lock(mutex);
    sink.WriteLine(line);
}

void Server::RemoveFinishedCalls() {
    MutexLock lock(mutex);
    for (size_t index = calls.Count(); index > 0; --index) {
        if (calls[index - 1]->done) {
            calls.RemoveAt(index - 1);
        }
    }
}

}  // namespace HarmonyMcp
