#include "TestFramework.h"

#include "App/Application.h"
#include "App/JobManager.h"
#include "Core/Json.h"
#include "Core/Thread.h"
#include "Mcp/LineStream.h"

#include <string.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

Array<String> OneArgument(const char* first) {
    Array<String> arguments;
    arguments.Push(String(first));
    return arguments;
}

Array<String> TwoArguments(const char* first, const char* second) {
    Array<String> arguments;
    arguments.Push(String(first));
    arguments.Push(String(second));
    return arguments;
}

struct ApplicationRun {
    Configuration configuration;
    HANDLE inputRead = nullptr;
    HANDLE inputWrite = nullptr;
    HANDLE outputRead = nullptr;
    HANDLE outputWrite = nullptr;
    int exitCode = -1;
    Thread thread;

    ApplicationRun() = default;
    ApplicationRun(const ApplicationRun&) = delete;
    ApplicationRun& operator=(const ApplicationRun&) = delete;

    ~ApplicationRun() {
        CloseInput();
        thread.Join();
        if (inputRead != nullptr) {
            CloseHandle(inputRead);
        }
        if (outputRead != nullptr) {
            CloseHandle(outputRead);
        }
        if (outputWrite != nullptr) {
            CloseHandle(outputWrite);
        }
    }

    bool Start(DWORD outputSize = 1024 * 1024) {
        if (!CreatePipe(&inputRead, &inputWrite, nullptr, 0)) {
            return false;
        }
        if (!CreatePipe(&outputRead, &outputWrite, nullptr, outputSize)) {
            return false;
        }
        return thread.Start(RunOnThread, this);
    }

    static void RunOnThread(void* rawRun) {
        ApplicationRun* run = static_cast<ApplicationRun*>(rawRun);
        run->exitCode = RunApplication(run->configuration, run->inputRead, run->outputWrite);
        // Mirror process exit. A regression that drops the last reply must
        // produce EOF in the test rather than leave the reader blocked.
        CloseHandle(run->outputWrite);
        run->outputWrite = nullptr;
    }

    void Send(const char* text) {
        DWORD written = 0;
        WriteFile(inputWrite, text, static_cast<DWORD>(strlen(text)), &written, nullptr);
        WriteFile(inputWrite, "\n", 1, &written, nullptr);
    }

    void CloseInput() {
        if (inputWrite != nullptr) {
            CloseHandle(inputWrite);
            inputWrite = nullptr;
        }
    }
};

JsonValue ReadMessage(LineReader& reader) {
    String line;
    if (reader.ReadLine(line) != LineStatus::Line) {
        return JsonValue();
    }
    JsonValue value;
    JsonParseError parseError;
    if (!ParseJson(line, value, parseError)) {
        return JsonValue();
    }
    return value;
}

}  // namespace

TEST_CASE(CommandLineOptions) {
    ApplicationOptions options;
    String problem;

    CHECK(ParseCommandLine(Array<String>(), options, problem));
    CHECK(!options.showVersion);
    CHECK(!options.showHelp);
    CHECK(options.configurationFile.IsEmpty());

    CHECK(ParseCommandLine(OneArgument("--version"), options, problem));
    CHECK(options.showVersion);
    CHECK(!options.showHelp);

    CHECK(ParseCommandLine(OneArgument("--help"), options, problem));
    CHECK(!options.showVersion);
    CHECK(options.showHelp);

    CHECK(ParseCommandLine(TwoArguments("--config", "a.json"), options, problem));
    CHECK_TEXT(options.configurationFile.Data(), "a.json");

    CHECK(!ParseCommandLine(OneArgument("--config"), options, problem));
    CHECK_TEXT(problem.Data(), "--config needs a file name");

    CHECK(!ParseCommandLine(OneArgument("--other"), options, problem));
    CHECK_TEXT(problem.Data(), "Unknown argument: --other");
}

TEST_CASE(RegisterToolsAddsTools) {
    ToolRegistry registry;
    CHECK(RegisterTools(registry));
    CHECK(registry.Find(String("env_doctor")) != nullptr);
    CHECK(registry.Find(String("job_status")) != nullptr);
    CHECK_INTEGER(registry.Count(), 47);
    const char* extra[] = {"window_trace", "frame_capture", "window_list", "window_wait",
                           "mouse_drag", "mouse_down", "mouse_move", "mouse_up"};
    for (const char* name : extra) {
        CHECK(registry.Find(String(name)) != nullptr);
    }
    CHECK(registry.Find(String("emulator_list")) != nullptr);
    CHECK(registry.Find(String("emulator_create")) != nullptr);
    CHECK(registry.Find(String("emulator_start")) != nullptr);
    CHECK(registry.Find(String("emulator_stop")) != nullptr);
    CHECK(registry.Find(String("emulator_delete")) != nullptr);
    CHECK(registry.Find(String("emulator_image_install")) != nullptr);
    CHECK(registry.Find(String("emulator_simulate")) != nullptr);
    CHECK(registry.Find(String("device_list")) != nullptr);
    CHECK(registry.Find(String("device_connect")) != nullptr);
    CHECK(registry.Find(String("device_info")) != nullptr);
    CHECK(registry.Find(String("device_file")) != nullptr);
    CHECK(registry.Find(String("device_forward")) != nullptr);
    CHECK(registry.Find(String("device_shell")) != nullptr);
    CHECK(registry.Find(String("project_create")) != nullptr);
    CHECK(registry.Find(String("project_info")) != nullptr);
    CHECK(registry.Find(String("project_deps")) != nullptr);
    CHECK(registry.Find(String("project_build")) != nullptr);
    CHECK(registry.Find(String("project_clean")) != nullptr);
    CHECK(registry.Find(String("project_lint")) != nullptr);
    CHECK(registry.Find(String("app_run")) != nullptr);
    CHECK(registry.Find(String("app_install")) != nullptr);
    CHECK(registry.Find(String("app_uninstall")) != nullptr);
    CHECK(registry.Find(String("app_launch")) != nullptr);
    CHECK(registry.Find(String("app_stop")) != nullptr);
    CHECK(registry.Find(String("app_info")) != nullptr);
    CHECK(registry.Find(String("ui_tree")) != nullptr);
    CHECK(registry.Find(String("ui_screenshot")) != nullptr);
    CHECK(registry.Find(String("ui_action")) != nullptr);
    CHECK(registry.Find(String("ui_wait")) != nullptr);
    CHECK(registry.Find(String("log_read")) != nullptr);
    CHECK(registry.Find(String("crash_read")) != nullptr);
    CHECK(registry.Find(String("perf_snapshot")) != nullptr);
    CHECK(registry.Find(String("test_run")) != nullptr);
    CHECK(registry.Find(String("docs_search")) != nullptr);
    CHECK(registry.Find(String("docs_read")) != nullptr);
    CHECK(registry.Find(String("i18n_check")) != nullptr);
    CHECK(registry.Find(String("i18n_screenshots")) != nullptr);
    CHECK(!RegisterTools(registry));
}

TEST_CASE(RegisteredToolsHaveValidSchemas) {
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    const JsonValue tools = registry.ListJson();
    CHECK_INTEGER(tools.Count(), registry.Count());
    for (size_t i = 0; i < tools.Count(); ++i) {
        const String name = tools.ItemAt(i).GetText("name");
        const JsonValue* schema = registry.FindInputSchema(name);
        REQUIRE(schema != nullptr);
        CHECK_TEXT(schema->GetText("type").Data(), "object");
        CHECK(schema->Find("properties") != nullptr);
        CHECK(!schema->GetBoolean("additionalProperties", true));
        CHECK(!tools.ItemAt(i).GetText("description").IsEmpty());
    }
}

TEST_CASE(RegisteredToolsRequireNonEmptyTargetsWhenProvided) {
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    const JsonValue tools = registry.ListJson();
    for (size_t i = 0; i < tools.Count(); ++i) {
        const JsonValue* schema = registry.FindInputSchema(tools.ItemAt(i).GetText("name"));
        REQUIRE(schema != nullptr);
        const JsonValue* properties = schema->Find("properties");
        REQUIRE(properties != nullptr);
        const char* targets[] = {"device", "project"};
        for (const char* target : targets) {
            const JsonValue* field = properties->Find(target);
            if (field != nullptr) {
                CHECK(field->GetInteger("minLength") >= 1);
            }
        }
    }
}

TEST_CASE(ApplicationServesModernClient) {
    ApplicationRun run;
    REQUIRE(run.Start());
    LineReader reader(run.outputRead);

    run.Send("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\",\"params\":{\"_meta\":{"
             "\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\","
             "\"io.modelcontextprotocol/clientCapabilities\":{}}}}");
    JsonValue listResponse = ReadMessage(reader);
    CHECK_INTEGER(listResponse.GetInteger("id"), 1);
    const JsonValue* listResult = listResponse.Find("result");
    REQUIRE(listResult != nullptr);
    const String listText = listResult->Serialize();
    CHECK(listText.Contains(String("\"env_doctor\"")));
    CHECK(listText.Contains(String("\"job_status\"")));

    run.Send("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{"
             "\"name\":\"job_status\",\"arguments\":{},"
             "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\","
             "\"io.modelcontextprotocol/clientCapabilities\":{}}}}");
    JsonValue callResponse = ReadMessage(reader);
    CHECK_INTEGER(callResponse.GetInteger("id"), 2);
    const JsonValue* callResult = callResponse.Find("result");
    REQUIRE(callResult != nullptr);
    const JsonValue* structured = callResult->Find("structuredContent");
    REQUIRE(structured != nullptr);
    CHECK_TEXT(structured->Serialize().Data(), "{\"jobs\":[]}");

    run.CloseInput();
    CHECK(run.thread.Wait(15000));
    CHECK_INTEGER(run.exitCode, 0);
}

TEST_CASE(ApplicationServesLegacyClient) {
    ApplicationRun run;
    REQUIRE(run.Start());
    LineReader reader(run.outputRead);

    run.Send("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{"
             "\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
             "\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}}");
    JsonValue initializeResponse = ReadMessage(reader);
    const JsonValue* initializeResult = initializeResponse.Find("result");
    REQUIRE(initializeResult != nullptr);
    const JsonValue* serverInformation = initializeResult->Find("serverInfo");
    REQUIRE(serverInformation != nullptr);
    CHECK_TEXT(serverInformation->GetText("name").Data(), "harmonyos-mcp");

    run.Send("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}");
    JsonValue pingResponse = ReadMessage(reader);
    CHECK_INTEGER(pingResponse.GetInteger("id"), 2);
    const JsonValue* pingResult = pingResponse.Find("result");
    REQUIRE(pingResult != nullptr);
    CHECK_TEXT(pingResult->Serialize().Data(), "{}");

    run.CloseInput();
    CHECK(run.thread.Wait(15000));
    CHECK_INTEGER(run.exitCode, 0);
}

TEST_CASE(ApplicationEndsWithoutInput) {
    ApplicationRun run;
    REQUIRE(run.Start());
    run.CloseInput();
    CHECK(run.thread.Wait(15000));
    CHECK_INTEGER(run.exitCode, 0);
}

TEST_CASE(ApplicationWaitsForCleanupBeyondFiveSeconds) {
    struct Sink final : MessageSink {
        void WriteLine(const String&) override {}
    } sink;
    struct Cleanup final : JobTask {
        Event& started;
        Event& complete;
        Cleanup(Event& startEvent, Event& completedEvent) : started(startEvent), complete(completedEvent) {}
        bool Run(const Event& cancellation, JobProgress&, JsonValue&) override {
            started.Signal();
            if (cancellation.Wait(2000)) {
                Sleep(100);
                complete.Signal();
            }
            return false;
        }
    };
    Event started;
    Event complete;
    JobManager jobs;
    ToolRegistry registry;
    Server server(ServerOptions{}, registry, ToolContext{}, sink);
    REQUIRE(!jobs.Start("cleanup", OwnedPointer<JobTask>(new Cleanup(started, complete))).IsEmpty());
    REQUIRE(started.Wait(1000));
    // Simulate six seconds already spent tearing down other work.
    CHECK(DrainSession(server, jobs, GetTickCount64() - 6000));
    CHECK(complete.IsSignaled());
}

TEST_CASE(ApplicationDrainsSlowReaderAfterEof) {
    ApplicationRun run;
    REQUIRE(run.Start(1024));
    run.Send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
    LineReader reader(run.outputRead);
    CHECK_INTEGER(ReadMessage(reader).GetInteger("id"), 1);
    run.Send(R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}})");
    run.CloseInput();
    Sleep(450);
    CHECK_INTEGER(ReadMessage(reader).GetInteger("id"), 2);
    CHECK(run.thread.Wait(5000));
    CHECK_INTEGER(run.exitCode, 0);
}

TEST_CASE(ApplicationGrantsDrainTimeAfterPreEofBackpressure) {
    ApplicationRun run;
    REQUIRE(run.Start(1024));
    run.Send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
    LineReader reader(run.outputRead);
    REQUIRE(ReadMessage(reader).GetInteger("id") == 1);
    run.Send(R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}})");
    DWORD available = 0;
    for (unsigned i = 0; i < 200 && available == 0; ++i) {
        Sleep(5);
        REQUIRE(PeekNamedPipe(run.outputRead, nullptr, 0, nullptr, &available, nullptr));
    }
    REQUIRE(available > 0);
    // The write was blocked for longer than the shutdown stall interval
    // before EOF. A client starting to read shortly after EOF can still drain it.
    Sleep(1800);
    REQUIRE(!run.thread.Wait(0));
    run.CloseInput();
    Sleep(250);
    const JsonValue response = ReadMessage(reader);
    CHECK_INTEGER(response.GetInteger("id"), 2);
    const JsonValue* result = response.Find("result");
    REQUIRE(result != nullptr);
    const JsonValue* tools = result->Find("tools");
    REQUIRE(tools != nullptr);
    CHECK(tools->IsArray() && tools->Count() > 0);
    CHECK(run.thread.Wait(5000));
    CHECK_INTEGER(run.exitCode, 0);
}

TEST_CASE(ApplicationDrainsCompletedCallAndSlowPipeAfterEof) {
    ApplicationRun run;
    REQUIRE(run.Start(1024));
    run.Send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
    LineReader reader(run.outputRead);
    REQUIRE(ReadMessage(reader).GetInteger("id") == 1);
    run.Send(R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}})");
    run.Send(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"job_status","arguments":{}}})");
    // The list fills the small pipe while job_status finishes behind it.
    DWORD available = 0;
    for (unsigned i = 0; i < 200 && available == 0; ++i) {
        Sleep(5);
        REQUIRE(PeekNamedPipe(run.outputRead, nullptr, 0, nullptr, &available, nullptr));
    }
    REQUIRE(available > 0);
    Sleep(250);
    run.CloseInput();
    // A 16 KiB synchronous write cannot finish inside the stall interval,
    // even though the client is reading continuously.
    String prefix;
    for (int i = 0; i < 16; ++i) {
        Sleep(120);
        char block[512];
        DWORD received = 0;
        REQUIRE(ReadFile(run.outputRead, block, sizeof(block), &received, nullptr) && received != 0);
        prefix.Append(block, received);
    }
    String rest;
    REQUIRE(reader.ReadLine(rest) == LineStatus::Line);
    JsonValue list;
    JsonParseError error;
    REQUIRE(ParseJson(prefix + rest, list, error));
    CHECK_INTEGER(list.GetInteger("id"), 2);
    const JsonValue call = ReadMessage(reader);
    CHECK_INTEGER(call.GetInteger("id"), 3);
    CHECK(call.Find("result") != nullptr);
    CHECK(run.thread.Wait(5000));
    CHECK_INTEGER(run.exitCode, 0);
}

TEST_CASE(ApplicationStopsWithUnreadFullPipe) {
    ApplicationRun run;
    REQUIRE(run.Start(1024));
    run.Send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
    LineReader reader(run.outputRead);
    CHECK_INTEGER(ReadMessage(reader).GetInteger("id"), 1);
    run.Send(R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}})");
    DWORD available = 0;
    for (unsigned i = 0; i < 200 && available == 0; ++i) {
        Sleep(5);
        REQUIRE(PeekNamedPipe(run.outputRead, nullptr, 0, nullptr, &available, nullptr));
    }
    CHECK(available > 0);
    run.Send(R"({"jsonrpc":"2.0","id":3,"method":"ping"})");
    run.Send(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":3}})");
    run.CloseInput();
    const bool stopped = run.thread.Wait(3000);
    if (!stopped) {
        CloseHandle(run.outputRead);
        run.outputRead = nullptr;
    }
    CHECK(stopped);
    CHECK_INTEGER(run.exitCode, 1);
}

}  // namespace HarmonyMcp
