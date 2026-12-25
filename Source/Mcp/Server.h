#pragma once

#include "Mcp/Tool.h"

namespace HarmonyMcp {

class MessageSink {
public:
    virtual ~MessageSink() = default;
    virtual void WriteLine(const String& line) = 0;   // line contains no line break
};

struct ServerOptions {
    String name;
    String title;
    String version;
    String instructions;
    size_t maximumConcurrentCalls = 8;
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
    void CancelAll();                                 // running calls are cancelled and send no response
    bool WaitForIdle(uint32_t timeoutMilliseconds);   // true when no call is running
private:
    struct CallRecord;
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
    Mutex mutex;                                      // guards calls, the flags of the records and sink
    Array<OwnedPointer<CallRecord>> calls;
};

}  // namespace HarmonyMcp
