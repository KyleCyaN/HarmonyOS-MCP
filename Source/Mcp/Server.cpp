#include "Mcp/Server.h"

#include "App/JobManager.h"
#include "Mcp/SchemaValidator.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const modernVersion = "2026-07-28";
const char* const legacyVersions[] = { "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };
const char* const versionKey = "io.modelcontextprotocol/protocolVersion";
const char* const capabilitiesKey = "io.modelcontextprotocol/clientCapabilities";
const char* const serverInfoKey = "io.modelcontextprotocol/serverInfo";

constexpr size_t queueByteLimit = 64 * 1024 * 1024;
constexpr size_t identifierByteLimit = 4096;
constexpr size_t errorEnvelopeBytes = 104;   // excludes the encoded id, leaves room for a 64-bit id at the minimum
constexpr JsonParseLimits requestLimits{65536, 512, true};

bool SameIdentifier(const JsonValue& left, const JsonValue& right) {
    return (left.IsInteger() && right.IsInteger() && left.AsInteger() == right.AsInteger()) ||
           (left.IsText() && right.IsText() && left.AsText() == right.AsText());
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
    bool resultReady = false;  // Execute returned, serialization or delivery may still be pending
    bool done = false;         // guarded by Server::mutex
    bool delivered = false;    // published by completion
    bool replaced = false;
    Event completion;
    Event cancellation;
    Thread thread;             // last member: destroyed (joined) first
};

Server::Server(const ServerOptions& serverOptions, const ToolRegistry& toolRegistry, const ToolContext& toolContext, MessageSink& messageSink)
    : options(serverOptions), registry(toolRegistry), baseContext(toolContext), sink(messageSink), legacySession(false) {
    if (options.maximumResponseBytes > queueByteLimit) {
        options.maximumResponseBytes = queueByteLimit;
    }
    if (options.maximumResponseBytes < 128 || !output.Start(RunOutput, this)) {
        outputFailed = true;
    }
}

Server::~Server() {
    CancelAll();
    for (auto& call : calls) {
        call->thread.Join();
    }
    {
        MutexLock lock(mutex);
        stopping = true;
        ready.Signal();
    }
    output.Join();
    calls.Clear();
}

bool Server::OutputFailed() {
    MutexLock lock(mutex);
    return outputFailed || Stalled(30000);
}

bool Server::Stalled(uint64_t milliseconds) const {
    if (!writing) {
        return false;
    }
    const uint64_t progress = sink.LastProgress();
    const uint64_t last = progress > writeStarted ? progress : writeStarted;
    return GetTickCount64() - last >= milliseconds;
}

bool Server::OutputStalled(uint64_t milliseconds) {
    MutexLock lock(mutex);
    return Stalled(milliseconds);
}

void Server::AbortOutput() {
    MutexLock lock(mutex);
    outputFailed = true;
    for (auto& record : calls) {
        if (!record->done && !record->cancelled) {
            Cancel(record.Get());
        }
    }
    if (writing) {
        CancelSynchronousIo(output.Handle());
    }
}

void Server::Complete(CallRecord* call, bool delivered) {
    if (!call) {
        return;
    }
    call->delivered = delivered && !call->cancelled && !call->replaced;
    if (baseContext.jobs) {
        baseContext.jobs->ReleaseRequest(call->cancellation, !call->delivered);
    }
    call->done = true;
    call->completion.Signal();
}

void Server::Send(const JsonValue& message, CallRecord* call) {
    String line = message.SerializeWithin(options.maximumResponseBytes);
    if (line.IsEmpty()) {
        JsonValue failure = JsonValue::NewObject();
        failure.SetText("jsonrpc", "2.0");
        if (const JsonValue* id = message.Find("id")) {
            failure.Set("id", *id);
        }
        JsonValue error = JsonValue::NewObject();
        error.SetInteger("code", -32603);
        error.SetText("message", "Response too large. Narrow the request.");
        failure.Set("error", Move(error));
        line = failure.SerializeWithin(options.maximumResponseBytes);
        if (line.IsEmpty()) {
            // Never enqueue an empty line, even if the error format changes.
            MutexLock lock(mutex);
            Complete(call, false);
            return;
        }
        if (call) {
            call->replaced = true;
        }
    }
    Enqueue(Move(line), call, message.Find("id"));
}

bool Server::InUse(const JsonValue& identifier) {
    MutexLock lock(mutex);
    for (const auto& record : calls) {
        if (!record->done && SameIdentifier(record->identifier, identifier)) {
            return true;
        }
    }
    for (const auto& reply : responses) {
        if (SameIdentifier(reply.identifier, identifier)) {
            return true;
        }
    }
    return writing && SameIdentifier(writingId, identifier);
}

void Server::Enqueue(String line, CallRecord* call, const JsonValue* identifier) {
    // A slow peer must not stall the reader or force unbounded buffering.
    MutexLock lock(mutex);
    if (call && call->cancelled) {
        Complete(call, false);
        return;
    }
    if (outputFailed || responses.Count() >= 256 || line.Length() > queueByteLimit - pendingBytes) {
        outputFailed = true;
        Complete(call, false);
        return;
    }
    pendingBytes += line.Length();
    responses.Push(Response{Move(line), call, identifier ? *identifier : JsonValue()});
    ready.Signal();
}

void Server::RunOutput(void* context) {
    Server& server = *static_cast<Server*>(context);
    for (;;) {
        server.ready.Wait(INFINITE);
        Response next = {};
        {
            MutexLock lock(server.mutex);
            if (server.responses.IsEmpty()) {
                if (server.stopping) {
                    return;
                }
                ResetEvent(server.ready.Handle());
                continue;
            }
            next = Move(server.responses[0]);
            server.responses.RemoveAt(0);
            if (server.outputFailed || (next.call && next.call->cancelled)) {
                server.pendingBytes -= next.line.Length();
                server.Complete(next.call, false);
                continue;
            }
            server.writing = true;
            server.writingId = Move(next.identifier);
            server.writeStarted = GetTickCount64();
        }
        server.sink.WriteLine(next.line);
        MutexLock lock(server.mutex);
        server.pendingBytes -= next.line.Length();
        server.writing = false;
        server.outputFailed = server.outputFailed || server.sink.HasFailed();
        server.Complete(next.call, !server.outputFailed);
    }
}

void Server::ProcessMessage(const String& line) {
    if (OutputFailed()) {
        return;
    }
    RemoveFinishedCalls();
    String trimmed = line.Trim();
    if (trimmed.IsEmpty()) {
        return;
    }

    JsonValue message;
    JsonParseError parseError;
    if (!ParseJson(trimmed, message, parseError, requestLimits)) {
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
        // Validate the encoded ID before dispatch. Even the fallback error
        // has to echo it, and some characters expand when JSON-escaped.
        const size_t room = options.maximumResponseBytes > errorEnvelopeBytes ?
            options.maximumResponseBytes - errorEnvelopeBytes : 0;
        if (identifier->SerializeWithin(room < identifierByteLimit ? room : identifierByteLimit).IsEmpty()) {
            WriteError(nullptr, -32600, "Invalid request: id is too long");
            return;
        }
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
    if (InUse(*validIdentifier)) {
        WriteError(validIdentifier, -32600, "Invalid request: id is already in use");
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

void Server::Cancel(CallRecord* call) {
    call->cancelled = true;
    call->cancellation.Signal();
    // An in-flight write owns its record until WriteLine returns. A queued
    // response can be discarded here, freeing both its byte budget and slot.
    for (size_t i = 0; i < responses.Count(); ++i) {
        if (responses[i].call == call) {
            pendingBytes -= responses[i].line.Length();
            responses.RemoveAt(i);
            Complete(call, false);
            return;
        }
    }
    if (baseContext.jobs) {
        baseContext.jobs->ReleaseRequest(call->cancellation, true);
    }
}

void Server::EndInput() {
    MutexLock lock(mutex);
    for (auto& record : calls) {
        if (!record->done && !record->resultReady) {
            Cancel(record.Get());
        }
    }
}

void Server::CancelAll() {
    MutexLock lock(mutex);
    for (size_t i = 0; i < calls.Count(); ++i) {
        CallRecord* record = calls[i].Get();
        if (!record->done) {
            Cancel(record);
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
            empty = calls.IsEmpty() && responses.IsEmpty() && !writing;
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
    Server& server = *record->server;
    ToolContext context = server.baseContext;
    {
        MutexLock lock(server.mutex);
        // Cancellation can arrive between creating the worker and scheduling it.
        if (record->cancelled || server.outputFailed || server.Stalled(30000) ||
            (context.cancellation && context.cancellation->IsSignaled())) {
            server.Complete(record, false);
            return;
        }
    }
    context.cancellation = &record->cancellation;
    OwnedPointer<UndeliveredAction> rollback;
    context.onUndelivered = &rollback;
    ToolResult toolResult = record->tool->Execute(record->arguments, context);
    bool drop = false;
    {
        MutexLock lock(server.mutex);
        record->resultReady = true;
        drop = record->cancelled || server.outputFailed;
        if (drop) {
            server.Complete(record, false);
        }
    }
    if (drop) {
        if (rollback) {
            rollback->Run();
        }
        return;
    }
    JsonValue result = toolResult.ToJson();
    record->server->FinishResult(result, record->modern);

    JsonValue response = JsonValue::NewObject();
    response.SetText("jsonrpc", "2.0");
    response.Set("id", record->identifier);
    response.Set("result", Move(result));
    record->server->Send(response, record);
    if (rollback) {
        // A blocked synchronous write still owns the CallRecord. Release
        // the device on cancellation without waiting for that write to finish.
        HANDLE events[] = {record->cancellation.Handle(), record->completion.Handle()};
        const DWORD outcome = WaitForMultipleObjects(2, events, FALSE, INFINITE);
        if (outcome != WAIT_OBJECT_0 + 1 || !record->delivered) {
            rollback->Run();
        }
    }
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
            Cancel(record);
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
        if (outputFailed || Stalled(30000)) {
            return;
        }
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
    Send(message, nullptr);
}

void Server::RemoveFinishedCalls() {
    MutexLock lock(mutex);
    for (size_t index = calls.Count(); index > 0; --index) {
        if (calls[index - 1]->done && calls[index - 1]->thread.Wait(0)) {
            calls.RemoveAt(index - 1);
        }
    }
}

}  // namespace HarmonyMcp
