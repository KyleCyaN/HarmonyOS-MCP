#include "TestFramework.h"

#include "Core/Thread.h"
#include "Mcp/Server.h"
#include "Mcp/Tool.h"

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
