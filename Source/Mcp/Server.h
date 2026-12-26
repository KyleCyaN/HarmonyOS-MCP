#pragma once

#include "Mcp/Tool.h"

namespace HarmonyMcp {

class MessageSink {
public:
    virtual ~MessageSink() = default;
    virtual void WriteLine(const String& line) = 0;   // line contains no line break
    virtual bool HasFailed() const noexcept { return false; }
    virtual uint64_t LastProgress() const noexcept { return 0; }
};

struct ServerOptions {
    String name;
    String title;
    String version;
    String instructions;
    size_t maximumConcurrentCalls = 8;
    size_t maximumResponseBytes = 64 * 1024 * 1024;  // minimum 128, includes an error and a numeric id
};

// ProcessMessage, ReportOversizedMessage, CancelAll and WaitForIdle are called from one thread, the reader thread.
class Server {
public:
    Server(const ServerOptions& serverOptions, const ToolRegistry& toolRegistry, const ToolContext& toolContext, MessageSink& messageSink);
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    ~Server();
    void ProcessMessage(const String& line);
    void ReportOversizedMessage();
    void EndInput();                                 // cancel unfinished work but deliver completed replies
    void CancelAll();                                 // running calls are cancelled and send no response
    bool WaitForIdle(uint32_t timeoutMilliseconds);   // true when no call is running
    bool OutputFailed();
    bool OutputStalled(uint64_t milliseconds);
    void AbortOutput();
private:
    struct CallRecord;
    struct Response {
        String line;
        CallRecord* call;
        JsonValue identifier;
    };
    static void RunOutput(void* context);
    void Cancel(CallRecord* call);                    // mutex held
    bool Stalled(uint64_t milliseconds) const;       // mutex held
    void Send(const JsonValue& message, CallRecord* call);
    void Enqueue(String line, CallRecord* call, const JsonValue* identifier);
    bool InUse(const JsonValue& identifier);
    void Complete(CallRecord* call, bool delivered);  // mutex held
    static void RunCall(void* rawRecord);
    void HandleNotification(const String& method, const JsonValue& parameters);
    void HandleRequest(const JsonValue& identifier, const String& method, const JsonValue& parameters);
    void HandleInitialize(const JsonValue& identifier, const JsonValue& parameters);
    void HandleToolCall(const JsonValue& identifier, const JsonValue& parameters, bool modern);
    void FinishResult(JsonValue& result, bool modern) const;
    void WriteResult(const JsonValue& identifier, JsonValue& result, bool modern);
    void WriteError(const JsonValue* identifier, int code, const String& message, const JsonValue* data = nullptr);
    void WriteMessage(const JsonValue& message);
    void RemoveFinishedCalls();
    ServerOptions options;
    const ToolRegistry& registry;
    ToolContext baseContext;
    MessageSink& sink;
    bool legacySession;
    Mutex mutex;                                      // states and queue, never held across I/O
    Array<OwnedPointer<CallRecord>> calls;
    Array<Response> responses;
    size_t pendingBytes = 0;
    uint64_t writeStarted = 0;
    JsonValue writingId;
    bool writing = false;
    bool outputFailed = false;
    bool stopping = false;
    Event ready;
    Thread output;
};

}  // namespace HarmonyMcp
