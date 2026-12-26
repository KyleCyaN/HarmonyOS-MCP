#include "TestFramework.h"

#include "Core/Thread.h"
#include "Mcp/LineStream.h"
#include "Mcp/Server.h"
#include "Mcp/Tool.h"
#include "Tools/ToolSupport.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

class CollectingSink : public MessageSink {
public:
    void WriteLine(const String& line) override {
        MutexLock lock(mutex);
        lines.Push(line);
    }

    size_t Count() const {
        MutexLock lock(mutex);
        return lines.Count();
    }

    JsonValue Take(size_t index) const {
        String line;
        {
            MutexLock lock(mutex);
            if (index >= lines.Count()) {
                return JsonValue();
            }
            line = lines[index];
        }
        JsonValue value;
        JsonParseError parseError;
        if (!ParseJson(line, value, parseError)) {
            return JsonValue();
        }
        return value;
    }

    bool WaitForCount(size_t count, uint32_t timeoutMilliseconds) const {
        const ULONGLONG startTime = GetTickCount64();
        for (;;) {
            if (Count() >= count) {
                return true;
            }
            if (GetTickCount64() - startTime >= static_cast<ULONGLONG>(timeoutMilliseconds)) {
                return false;
            }
            Sleep(5);
        }
    }

private:
    mutable Mutex mutex;
    Array<String> lines;
};

class EchoTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description;
        description.name = "echo";
        description.title = "Echo";
        description.description = "Returns the text.";
        description.inputSchema = BuildSchema();
        description.readOnly = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        (void)context;
        return ToolResult::Success(arguments.GetText("text"));
    }

private:
    static JsonValue BuildSchema() {
        JsonValue schema;
        JsonParseError parseError;
        ParseJson(String("{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"}},\"required\":[\"text\"],\"additionalProperties\":false}"), schema, parseError);
        return schema;
    }
};

class WaitingTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description;
        description.name = "waiting";
        description.title = "Waiting";
        description.description = "Waits for cancellation.";
        description.inputSchema = BuildSchema();
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        (void)arguments;
        context.cancellation->Wait(10000);
        return ToolResult::Success("finished");
    }

private:
    static JsonValue BuildSchema() {
        JsonValue schema;
        JsonParseError parseError;
        ParseJson(String("{\"type\":\"object\",\"properties\":{}}"), schema, parseError);
        return schema;
    }
};

class PendingJob : public JobTask {
public:
    explicit PendingJob(Event& started) : signal(started) {}
    bool Run(const Event& cancellation, JobProgress&, JsonValue&) override {
        signal.Signal();
        cancellation.Wait(10000);
        return false;
    }
private:
    Event& signal;
};

class PendingTool : public WaitingTool {
public:
    Event started;
    int64_t waitSeconds = 10;
    ToolResult Execute(const JsonValue&, const ToolContext& context) override {
        return StartJob(context, "pending", OwnedPointer<JobTask>(new PendingJob(started)), waitSeconds);
    }
};

class BlockingSink : public MessageSink {
public:
    Event entered;
    Event release;
    bool fail = false;
    bool HasFailed() const noexcept override { return fail; }
    void WriteLine(const String&) override {
        entered.Signal();
        release.Wait(5000);
    }
};

class RecordRollback final : public UndeliveredAction {
public:
    explicit RecordRollback(Event& signal) : rolledBack(signal) {}
    void Run() override { rolledBack.Signal(); }
private:
    Event& rolledBack;
};

class ObservedTool final : public WaitingTool {
public:
    Event executed;
    Event rolledBack;
    ToolResult Execute(const JsonValue&, const ToolContext& context) override {
        executed.Signal();
        context.onUndelivered->Reset(new RecordRollback(rolledBack));
        String value;
        for (size_t i = 0; i < 65536; ++i) {
            value.AppendCharacter('x');
        }
        return ToolResult::Success(value);
    }
};

struct Fixture {
    CollectingSink sink;
    ToolRegistry registry;
    OwnedPointer<Server> server;

    Fixture() {
        registry.Add(OwnedPointer<Tool>(new EchoTool()));
        registry.Add(OwnedPointer<Tool>(new WaitingTool()));
        ServerOptions serverOptions;
        serverOptions.name = "test-server";
        serverOptions.version = "1.2.3";
        serverOptions.instructions = "Use it.";
        serverOptions.maximumConcurrentCalls = 2;
        ToolContext toolContext;
        server.Reset(new Server(serverOptions, registry, toolContext, sink));
    }
};

String ModernRequest(const char* identifierText, const char* method, const char* extraParameters) {
    String request = "{\"jsonrpc\":\"2.0\",\"id\":";
    request.Append(identifierText);
    request.Append(",\"method\":\"");
    request.Append(method);
    request.Append("\",\"params\":{");
    request.Append(extraParameters);
    request.Append("\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",");
    request.Append("\"io.modelcontextprotocol/clientCapabilities\":{}}}}");
    return request;
}

int64_t ErrorCode(const JsonValue& response) {
    const JsonValue* error = response.Find("error");
    if (error == nullptr) {
        return 0;
    }
    return error->GetInteger("code");
}

}  // namespace

TEST_CASE(ServerDiscover) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("1", "server/discover", ""));
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    CHECK_INTEGER(fixture.sink.Count(), 1);

    JsonValue response = fixture.sink.Take(0);
    CHECK_INTEGER(response.GetInteger("id"), 1);
    const JsonValue* result = response.Find("result");
    REQUIRE(result != nullptr);
    CHECK_TEXT(result->GetText("resultType").Data(), "complete");

    const JsonValue* supportedVersions = result->Find("supportedVersions");
    REQUIRE(supportedVersions != nullptr);
    CHECK_TEXT(supportedVersions->Serialize().Data(), "[\"2026-07-28\"]");

    const JsonValue* capabilities = result->Find("capabilities");
    REQUIRE(capabilities != nullptr);
    CHECK_TEXT(capabilities->Serialize().Data(), "{\"tools\":{}}");

    const JsonValue* meta = result->Find("_meta");
    REQUIRE(meta != nullptr);
    const JsonValue* serverInfo = meta->Find("io.modelcontextprotocol/serverInfo");
    REQUIRE(serverInfo != nullptr);
    CHECK_TEXT(serverInfo->GetText("name").Data(), "test-server");

    CHECK_TEXT(result->GetText("cacheScope").Data(), "public");
    CHECK_INTEGER(result->GetInteger("ttlMs"), 3600000);
}

TEST_CASE(ServerRequiresMeta) {
    Fixture fixture;
    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}");
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    const JsonValue response = fixture.sink.Take(0);
    CHECK_INTEGER(ErrorCode(response), -32602);
    const JsonValue* error = response.Find("error");
    REQUIRE(error != nullptr);
    CHECK_TEXT(error->GetText("message").Data(), "Invalid params: _meta must contain io.modelcontextprotocol/protocolVersion");

    fixture.server->ProcessMessage(
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\"}}}");
    REQUIRE(fixture.sink.WaitForCount(2, 5000));
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(1)), -32602);
}

TEST_CASE(ServerRejectsParametersThatAreNoObject) {
    Fixture fixture;
    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\",\"params\":[]}");
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    const JsonValue response = fixture.sink.Take(0);
    CHECK_INTEGER(ErrorCode(response), -32602);
    const JsonValue* error = response.Find("error");
    REQUIRE(error != nullptr);
    CHECK_TEXT(error->GetText("message").Data(), "Invalid params: params must be an object");
}

TEST_CASE(ServerUnsupportedVersion) {
    Fixture fixture;
    fixture.server->ProcessMessage(
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\",\"params\":{\"_meta\":{"
        "\"io.modelcontextprotocol/protocolVersion\":\"2030-01-01\","
        "\"io.modelcontextprotocol/clientCapabilities\":{}}}}");
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue response = fixture.sink.Take(0);
    CHECK_INTEGER(ErrorCode(response), -32022);
    const JsonValue* error = response.Find("error");
    REQUIRE(error != nullptr);
    const JsonValue* data = error->Find("data");
    REQUIRE(data != nullptr);
    CHECK_TEXT(data->Serialize().Data(), "{\"supported\":[\"2026-07-28\"],\"requested\":\"2030-01-01\"}");
}

TEST_CASE(ServerModernList) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("1", "tools/list", ""));
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue response = fixture.sink.Take(0);
    const JsonValue* result = response.Find("result");
    REQUIRE(result != nullptr);
    const JsonValue* tools = result->Find("tools");
    REQUIRE(tools != nullptr);
    REQUIRE(tools->Count() == 2);
    CHECK_TEXT(tools->ItemAt(0).GetText("name").Data(), "echo");
    CHECK_TEXT(tools->ItemAt(1).GetText("name").Data(), "waiting");
    CHECK_INTEGER(result->GetInteger("ttlMs"), 300000);
}

TEST_CASE(ServerModernPingIsUnknown) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("1", "ping", ""));
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(0)), -32601);
}

TEST_CASE(ServerLegacyHandshake) {
    Fixture fixture;
    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\"}}");
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue initializeResponse = fixture.sink.Take(0);
    const JsonValue* result = initializeResponse.Find("result");
    REQUIRE(result != nullptr);
    CHECK_TEXT(result->GetText("protocolVersion").Data(), "2025-06-18");
    CHECK(result->Find("resultType") == nullptr);
    const JsonValue* serverInfo = result->Find("serverInfo");
    REQUIRE(serverInfo != nullptr);
    CHECK_TEXT(serverInfo->GetText("name").Data(), "test-server");

    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}");
    CHECK_INTEGER(fixture.sink.Count(), 1);

    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}");
    REQUIRE(fixture.sink.WaitForCount(2, 5000));
    JsonValue pingResponse = fixture.sink.Take(1);
    const JsonValue* pingResult = pingResponse.Find("result");
    REQUIRE(pingResult != nullptr);
    CHECK_TEXT(pingResult->Serialize().Data(), "{}");

    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\"}");
    REQUIRE(fixture.sink.WaitForCount(3, 5000));
    JsonValue listResponse = fixture.sink.Take(2);
    const JsonValue* listResult = listResponse.Find("result");
    REQUIRE(listResult != nullptr);
    CHECK(listResult->Find("ttlMs") == nullptr);
    const JsonValue* listTools = listResult->Find("tools");
    REQUIRE(listTools != nullptr);
    REQUIRE(listTools->Count() == 2);
    CHECK_TEXT(listTools->ItemAt(0).GetText("name").Data(), "echo");
    CHECK_TEXT(listTools->ItemAt(1).GetText("name").Data(), "waiting");

    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"1999-01-01\"}}");
    REQUIRE(fixture.sink.WaitForCount(4, 5000));
    JsonValue fallbackResponse = fixture.sink.Take(3);
    const JsonValue* fallbackResult = fallbackResponse.Find("result");
    REQUIRE(fallbackResult != nullptr);
    CHECK_TEXT(fallbackResult->GetText("protocolVersion").Data(), "2025-11-25");
}

TEST_CASE(ServerToolCall) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("\"a\"", "tools/call", "\"name\":\"echo\",\"arguments\":{\"text\":\"hi\"},"));
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue response = fixture.sink.Take(0);
    CHECK(response.GetText("id") == String("a"));
    const JsonValue* result = response.Find("result");
    REQUIRE(result != nullptr);
    const JsonValue* content = result->Find("content");
    REQUIRE(content != nullptr);
    REQUIRE(content->Count() > 0);
    CHECK_TEXT(content->ItemAt(0).GetText("text").Data(), "hi");
    CHECK(!result->GetBoolean("isError", true));
    CHECK_TEXT(result->GetText("resultType").Data(), "complete");
}

TEST_CASE(ServerLargeReplyDoesNotBreakOtherRequests) {
    ServerOptions options;
    options.maximumResponseBytes = 512;
    CollectingSink sink;
    ToolRegistry registry;
    REQUIRE(registry.Add(OwnedPointer<Tool>(new EchoTool())));
    Server server(options, registry, ToolContext{}, sink);
    String value;
    for (int i = 0; i < 1024; ++i) {
        value.AppendCharacter('x');
    }
    const String extra = String(R"("name":"echo","arguments":{"text":")") + value + R"("},)";
    server.ProcessMessage(ModernRequest("17", "tools/call", extra.Data()));
    REQUIRE(sink.WaitForCount(1, 2000));
    CHECK_INTEGER(sink.Take(0).GetInteger("id"), 17);
    CHECK_INTEGER(ErrorCode(sink.Take(0)), -32603);
    CHECK(!server.OutputFailed());
    server.ProcessMessage(ModernRequest("18", "tools/call", R"("name":"echo","arguments":{"text":"ok"},)"));
    REQUIRE(sink.WaitForCount(2, 2000));
    CHECK(sink.Take(1).Find("result") != nullptr);
    const JsonValue escaped = JsonValue::FromText("\n");
    CHECK(escaped.SerializeWithin(3).IsEmpty());
    CHECK(escaped.SerializeWithin(4) == escaped.Serialize());
}

TEST_CASE(ServerRejectsOversizedEscapedIdentifierBeforeDispatch) {
    ServerOptions options;
    options.maximumResponseBytes = 512;
    CollectingSink sink;
    ToolRegistry registry;
    ObservedTool* observer = new ObservedTool();
    REQUIRE(registry.Add(OwnedPointer<Tool>(observer)));
    Server server(options, registry, ToolContext{}, sink);
    String id("\"");
    for (unsigned i = 0; i < 100; ++i) {
        id.AppendCharacter('\x7f');
    }
    id.AppendCharacter('"');
    server.ProcessMessage(ModernRequest(id.Data(), "tools/call", R"("name":"waiting","arguments":{},)"));
    REQUIRE(server.WaitForIdle(2000));
    CHECK(!observer->executed.IsSignaled());
    const JsonValue rejected = sink.Take(0);
    CHECK_INTEGER(ErrorCode(rejected), -32600);
    CHECK(rejected.Find("id") == nullptr);
    CHECK(rejected.Serialize().Length() <= options.maximumResponseBytes);
    server.ProcessMessage(ModernRequest("9", "tools/call", R"("name":"waiting","arguments":{},)"));
    REQUIRE(server.WaitForIdle(2000));
    CHECK(observer->executed.IsSignaled());
    CHECK(observer->rolledBack.IsSignaled());
    CHECK_INTEGER(ErrorCode(sink.Take(1)), -32603);
    CHECK_INTEGER(sink.Take(1).GetInteger("id"), 9);
    CHECK(!server.OutputFailed());
}

TEST_CASE(ServerRejectsMalformedCancellationAndWideRequests) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest(R"("\ufffd")", "tools/call", R"("name":"waiting","arguments":{},)"));
    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":\"\xff\"}}");
    fixture.server->ProcessMessage(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":"\ud800"}})");
    REQUIRE(fixture.sink.WaitForCount(2, 2000));
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(0)), -32700);
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(1)), -32700);
    CHECK(!fixture.server->WaitForIdle(30));
    fixture.server->ProcessMessage(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":"\ufffd"}})");
    REQUIRE(fixture.server->WaitForIdle(2000));
    String wide("{");
    for (int i = 0; i < 513; ++i) {
        wide.Append(String::Format("%s\"key%d\":0", i == 0 ? "" : ",", i));
    }
    wide.Append("}");
    fixture.server->ProcessMessage(wide);
    String many("[0");
    for (int i = 1; i < 65536; ++i) {
        many.Append(",0");
    }
    many.Append("]");
    fixture.server->ProcessMessage(many);
    fixture.server->ProcessMessage(ModernRequest("2", "server/discover", ""));
    REQUIRE(fixture.sink.WaitForCount(5, 3000));
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(2)), -32700);
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(3)), -32700);
    CHECK_INTEGER(fixture.sink.Take(4).GetInteger("id"), 2);
}

TEST_CASE(ServerWorkerSkipsExecutionWhenAlreadyCancelled) {
    ToolRegistry registry;
    ObservedTool* observer = new ObservedTool();
    REQUIRE(registry.Add(OwnedPointer<Tool>(observer)));
    CollectingSink sink;
    Event cancelled;
    cancelled.Signal();
    ToolContext context;
    context.cancellation = &cancelled;
    Server server(ServerOptions{}, registry, context, sink);
    server.ProcessMessage(ModernRequest("1", "tools/call", R"("name":"waiting","arguments":{},)"));
    REQUIRE(server.WaitForIdle(2000));
    CHECK(!observer->executed.IsSignaled());
    CHECK_INTEGER(sink.Count(), 0);
}

TEST_CASE(ServerRollsBackWhileOwnPipeWriteIsBlocked) {
    ToolRegistry registry;
    ObservedTool* observer = new ObservedTool();
    REQUIRE(registry.Add(OwnedPointer<Tool>(observer)));
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    REQUIRE(CreatePipe(&read, &write, nullptr, 1024));
    {
        LineWriter sink(write);
        Server server(ServerOptions{}, registry, ToolContext{}, sink);
        server.ProcessMessage(ModernRequest("7", "tools/call", R"("name":"waiting","arguments":{},)"));
        DWORD available = 0;
        for (unsigned i = 0; i < 200 && available == 0; ++i) {
            Sleep(5);
            if (!PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr)) {
                break;
            }
        }
        CHECK(available > 0);
        server.ProcessMessage(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":7}})");
        CHECK(observer->rolledBack.Wait(1500));
        CHECK(!server.WaitForIdle(20));
        CloseHandle(read);
        CHECK(server.WaitForIdle(2000));
    }
    CloseHandle(write);
}

TEST_CASE(ServerEofKeepsCompletedResponseInFlight) {
    ToolRegistry registry;
    ObservedTool* observer = new ObservedTool();
    REQUIRE(registry.Add(OwnedPointer<Tool>(observer)));
    BlockingSink sink;
    Server server(ServerOptions{}, registry, ToolContext{}, sink);
    server.ProcessMessage(ModernRequest("8", "tools/call", R"("name":"waiting","arguments":{},)"));
    REQUIRE(sink.entered.Wait(2000));
    server.EndInput();
    sink.release.Signal();
    CHECK(server.WaitForIdle(2000));
    CHECK(!observer->rolledBack.IsSignaled());
}

TEST_CASE(ServerInvalidArguments) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("1", "tools/call", "\"name\":\"echo\",\"arguments\":{},"));
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue response = fixture.sink.Take(0);
    const JsonValue* result = response.Find("result");
    REQUIRE(result != nullptr);
    CHECK(result->GetBoolean("isError", false));
    const JsonValue* content = result->Find("content");
    REQUIRE(content != nullptr);
    REQUIRE(content->Count() > 0);
    CHECK_TEXT(content->ItemAt(0).GetText("text").Data(), "Invalid arguments: arguments.text is required");
}

TEST_CASE(ServerUnknownTool) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("1", "tools/call", "\"name\":\"nothing\",\"arguments\":{},"));
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue response = fixture.sink.Take(0);
    CHECK_INTEGER(ErrorCode(response), -32602);
    const JsonValue* error = response.Find("error");
    REQUIRE(error != nullptr);
    CHECK_TEXT(error->GetText("message").Data(), "Unknown tool: nothing");
}

TEST_CASE(ServerCancelSuppressesResponse) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("5", "tools/call", "\"name\":\"waiting\",\"arguments\":{},"));
    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\",\"params\":{\"requestId\":5}}");
    CHECK(fixture.server->WaitForIdle(5000));
    CHECK_INTEGER(fixture.sink.Count(), 0);
}

TEST_CASE(ServerCancelStopsJobWhileAnotherResponseIsBlocked) {
    ToolRegistry registry;
    PendingTool* pending = new PendingTool();
    REQUIRE(registry.Add(OwnedPointer<Tool>(pending)));
    REQUIRE(registry.Add(OwnedPointer<Tool>(new EchoTool())));
    JobManager jobs;
    ToolContext context;
    context.jobs = &jobs;
    BlockingSink sink;
    ServerOptions options;
    Server server(options, registry, context, sink);
    server.ProcessMessage(ModernRequest("5", "tools/call", "\"name\":\"waiting\",\"arguments\":{},"));
    REQUIRE(pending->started.Wait(2000));
    server.ProcessMessage(ModernRequest("6", "tools/call", "\"name\":\"echo\",\"arguments\":{\"text\":\"one\"},"));
    REQUIRE(sink.entered.Wait(2000));
    const uint64_t start = GetTickCount64();
    server.ProcessMessage(R"json({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":5}})json");
    CHECK(jobs.WaitForFinish("job-1", 2000, nullptr));
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot("job-1", snapshot));
    CHECK(snapshot.state == JobState::Cancelled);
    CHECK(GetTickCount64() - start < 3000);
    sink.release.Signal();
    CHECK(server.WaitForIdle(2000));
}

TEST_CASE(ServerCallLimit) {
    Fixture fixture;
    fixture.server->ProcessMessage(ModernRequest("1", "tools/call", "\"name\":\"waiting\",\"arguments\":{},"));
    fixture.server->ProcessMessage(ModernRequest("2", "tools/call", "\"name\":\"waiting\",\"arguments\":{},"));
    fixture.server->ProcessMessage(ModernRequest("3", "tools/call", "\"name\":\"waiting\",\"arguments\":{},"));
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue limitResponse = fixture.sink.Take(0);
    const JsonValue* limitResult = limitResponse.Find("result");
    REQUIRE(limitResult != nullptr);
    CHECK(limitResult->GetBoolean("isError", false));

    fixture.server->ProcessMessage(ModernRequest("1", "tools/call", "\"name\":\"waiting\",\"arguments\":{},"));
    REQUIRE(fixture.sink.WaitForCount(2, 5000));
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(1)), -32600);

    fixture.server->CancelAll();
    CHECK(fixture.server->WaitForIdle(5000));
}

TEST_CASE(ServerRejectsActiveIdBeforeInitializeAndArgumentValidation) {
    class TrackedEcho final : public EchoTool {
    public:
        Event executed;
        ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
            executed.Signal();
            return EchoTool::Execute(arguments, context);
        }
    };
    ToolRegistry registry;
    PendingTool* pending = new PendingTool();
    REQUIRE(registry.Add(OwnedPointer<Tool>(pending)));
    TrackedEcho* echo = new TrackedEcho();
    REQUIRE(registry.Add(OwnedPointer<Tool>(echo)));
    JobManager jobs;
    ToolContext context;
    context.jobs = &jobs;
    CollectingSink sink;
    Server server(ServerOptions{}, registry, context, sink);
    server.ProcessMessage(ModernRequest("7", "tools/call", R"("name":"waiting","arguments":{},)"));
    REQUIRE(pending->started.Wait(2000));

    server.ProcessMessage(R"({"jsonrpc":"2.0","id":7,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
    server.ProcessMessage(ModernRequest("7", "tools/call", R"("name":"echo","arguments":{},)"));
    // A successful initialize would have enabled a legacy ping without _meta.
    server.ProcessMessage(R"({"jsonrpc":"2.0","id":8,"method":"ping"})");
    REQUIRE(sink.WaitForCount(3, 2000));
    CHECK_INTEGER(ErrorCode(sink.Take(0)), -32600);
    CHECK_INTEGER(ErrorCode(sink.Take(1)), -32600);
    CHECK_INTEGER(sink.Take(2).GetInteger("id"), 8);
    CHECK_INTEGER(ErrorCode(sink.Take(2)), -32602);
    CHECK(!jobs.WaitForFinish("job-1", 0, nullptr));
    server.ProcessMessage(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":7}})");
    CHECK(server.WaitForIdle(2000));
    CHECK(jobs.WaitForFinish("job-1", 2000, nullptr));
    CHECK(!echo->executed.IsSignaled());
    CHECK_INTEGER(sink.Count(), 3);
}

TEST_CASE(ServerKeepsJobCancellableUntilDelivery) {
    for (int mode = 0; mode < 3; ++mode) {
        ToolRegistry registry;
        PendingTool* pending = new PendingTool();
        pending->waitSeconds = 0;
        REQUIRE(registry.Add(OwnedPointer<Tool>(pending)));
        JobManager jobs;
        ToolContext context;
        context.jobs = &jobs;
        BlockingSink sink;
        sink.fail = mode == 1;
        ServerOptions options;
        Server server(options, registry, context, sink);
        server.ProcessMessage(ModernRequest("5", "tools/call", R"("name":"waiting","arguments":{},)"));
        REQUIRE(pending->started.Wait(2000));
        REQUIRE(sink.entered.Wait(2000));
        const char* cancel = R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":5}})";
        if (mode == 0) {
            server.ProcessMessage(cancel);
            CHECK(jobs.WaitForFinish("job-1", 1500, nullptr));
        }
        sink.release.Signal();
        REQUIRE(server.WaitForIdle(2000));
        if (mode == 2) {
            server.ProcessMessage(cancel);
            CHECK(!jobs.WaitForFinish("job-1", 30, nullptr));
            jobs.CancelAll();
        }
        CHECK(jobs.WaitForFinish("job-1", 1500, nullptr));
        JobSnapshot snapshot;
        REQUIRE(jobs.Snapshot("job-1", snapshot));
        CHECK(snapshot.state == JobState::Cancelled);
    }
}

TEST_CASE(ServerMalformedInput) {
    Fixture fixture;
    fixture.server->ProcessMessage("{");
    REQUIRE(fixture.sink.WaitForCount(1, 5000));
    JsonValue parseResponse = fixture.sink.Take(0);
    CHECK_INTEGER(ErrorCode(parseResponse), -32700);
    CHECK(parseResponse.Find("id") == nullptr);

    fixture.server->ProcessMessage("[]");
    REQUIRE(fixture.sink.WaitForCount(2, 5000));
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(1)), -32600);

    fixture.server->ProcessMessage("{\"jsonrpc\":\"1.0\",\"id\":1,\"method\":\"x\"}");
    REQUIRE(fixture.sink.WaitForCount(3, 5000));
    JsonValue versionResponse = fixture.sink.Take(2);
    CHECK_INTEGER(ErrorCode(versionResponse), -32600);
    CHECK_INTEGER(versionResponse.GetInteger("id", -1), 1);

    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":null,\"method\":\"x\"}");
    REQUIRE(fixture.sink.WaitForCount(4, 5000));
    CHECK_INTEGER(ErrorCode(fixture.sink.Take(3)), -32600);

    fixture.server->ProcessMessage("");
    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":9,\"result\":{}}");
    CHECK_INTEGER(fixture.sink.Count(), 4);

    fixture.server->ProcessMessage("{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\"}}");
    REQUIRE(fixture.sink.WaitForCount(5, 5000));
    fixture.server->ProcessMessage("{");
    REQUIRE(fixture.sink.WaitForCount(6, 5000));
    JsonValue legacyParseResponse = fixture.sink.Take(5);
    const JsonValue* legacyId = legacyParseResponse.Find("id");
    REQUIRE(legacyId != nullptr);
    CHECK(legacyId->IsNull());
}

}  // namespace HarmonyMcp
