#include "TestFramework.h"

#include "App/Application.h"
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

    bool Start() {
        if (!CreatePipe(&inputRead, &inputWrite, nullptr, 0)) {
            return false;
        }
        if (!CreatePipe(&outputRead, &outputWrite, nullptr, 1024 * 1024)) {
            return false;
        }
        return thread.Start(RunOnThread, this);
    }

    static void RunOnThread(void* rawRun) {
        ApplicationRun* run = static_cast<ApplicationRun*>(rawRun);
        run->exitCode = RunApplication(run->configuration, run->inputRead, run->outputWrite);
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
    CHECK_INTEGER(registry.Count(), 39);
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

}  // namespace HarmonyMcp
