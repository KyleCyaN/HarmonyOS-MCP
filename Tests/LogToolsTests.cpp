#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/LogTools.h"

namespace HarmonyMcp {

namespace {

const char* const deviceListRule =
    "{\"match\":\"list targets\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\n\"}";

const char* const hilogRule =
    "{\"match\":\"hilog\",\"output\":\"2026-12-25 05:14:10.000   465  1274 I A01234/Demo: first\\r\\n"
    "2026-12-25 05:14:17.983   465  1274 E A01234/Demo: Second\\r\\nmore\\r\\n\"}";

const char* const crashListRule =
    "{\"match\":\"ls -t\",\"output\":\"jscrash-com.example.demo-200-20261225051133275.log\\r\\n"
    "cppcrash-com.example.demo-100-20261225052133275.log\\r\\n\"}";

const char* const crashTextRule =
    "{\"match\":\"head -c\",\"output\":\"Reason:Error\\nStacktrace:\\n    at build\\n\\n\"}";

String RulesText(const char* const* rules, size_t ruleCount) {
    String text = String("[");
    text.Append(deviceListRule);
    for (size_t i = 0; i < ruleCount; ++i) {
        text.Append(",");
        text.Append(rules[i]);
    }
    text.Append("]");
    return text;
}

bool HilogCallContains(const FakeDeveco& fake, const char* text) {
    const JsonValue calls = fake.HdcCalls();
    for (size_t i = calls.Count(); i > 0; --i) {
        const String line = CallLine(calls, i - 1);
        if (line.Contains("hilog -x")) {
            return line.Contains(text);
        }
    }
    return false;
}

}  // namespace

TEST_CASE(ToolLogRead) {
    FakeDeveco fake("ToolLogRead");
    REQUIRE(fake.IsReady());
    const char* const runningRules[] = {
        "{\"match\":\"pidof\",\"output\":\"465\\r\\n\"}",
        hilogRule,
    };
    const String runningText = RulesText(runningRules, 2);
    fake.SetHdcRules(runningText.Data());
    const ToolResult appResult = CallTool(CreateLogReadTool(), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(!appResult.IsError());
    const JsonValue appData = DataOf(appResult);
    CHECK_INTEGER(appData.GetInteger(String("matchCount"), -1), 2);
    const JsonValue* processIds = appData.Find(String("processIds"));
    REQUIRE(processIds != nullptr);
    REQUIRE(processIds->Count() == 1);
    CHECK_INTEGER(processIds->ItemAt(0).AsInteger(0), 465);
    CHECK(HilogCallContains(fake, " -t app -P 465"));
    CHECK(HilogCallContains(fake, " -L I,W,E,F "));

    const char* const noAppRules[] = {hilogRule};
    const String noAppText = RulesText(noAppRules, 1);
    fake.SetHdcRules(noAppText.Data());
    const ToolResult plainResult = CallTool(CreateLogReadTool(), "{}", &fake.Settings(), nullptr);
    CHECK(!plainResult.IsError());
    CHECK(!HilogCallContains(fake, " -t app"));

    const char* const stoppedRules[] = {
        "{\"match\":\"pidof\",\"output\":\"\"}",
    };
    const String stoppedText = RulesText(stoppedRules, 1);
    fake.SetHdcRules(stoppedText.Data());
    const ToolResult stoppedResult = CallTool(CreateLogReadTool(), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(stoppedResult.IsError());
    CHECK(TextOf(stoppedResult).Contains(String("is not running")));

    const ToolResult bothResult = CallTool(
        CreateLogReadTool(), "{\"app\":\"com.example.demo\",\"processId\":465}", &fake.Settings(), nullptr);
    CHECK(bothResult.IsError());
    CHECK_TEXT(TextOf(bothResult).Data(), "Use either app or processId.");
}

TEST_CASE(CrashReadRejectsEmptyFileBeforeHdc) {
    FakeDeveco fake("CrashReadEmptyFile");
    REQUIRE(fake.IsReady());
    CHECK(CallTool(CreateCrashReadTool(), R"({"file":""})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateCrashReadTool(), R"({"file":"","latest":true})", &fake.Settings(), nullptr).IsError());
    CHECK(fake.HdcCalls().Count() == 0);
}

TEST_CASE(ToolLogsRejectExplicitEmptyAppBeforeHdc) {
    FakeDeveco fake("ToolLogsEmptyApp");
    REQUIRE(fake.IsReady());
    const char* const rules[] = {hilogRule, crashListRule, crashTextRule};
    fake.SetHdcRules(RulesText(rules, 3).Data());
    CHECK(CallTool(CreateLogReadTool(), R"({"app":""})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateCrashReadTool(), R"({"app":""})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateCrashReadTool(), R"({"app":"","latest":true})", &fake.Settings(), nullptr).IsError());
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
}

TEST_CASE(ToolLogsRejectFailedDeviceCommandsDespiteHdcSuccess) {
    FakeDeveco fake("ToolLogsShellFailure");
    REQUIRE(fake.IsReady());
    const char* const rules[] = {
        R"({"match":"hilog","output":"2026-12-25 05:14:10.000 465 partial\n","shellExitCode":1,"exitCode":0})",
        R"({"match":"ls -t","output":"jscrash-com.example.demo-200-20261225051133275.log\n","shellExitCode":1,"exitCode":0})"
    };
    fake.SetHdcRules(RulesText(rules, 2).Data());
    const ToolResult log = CallTool(CreateLogReadTool(), "{}", &fake.Settings(), nullptr);
    CHECK(log.IsError());
    CHECK(TextOf(log).Contains("hilog"));
    const ToolResult crashes = CallTool(CreateCrashReadTool(), "{}", &fake.Settings(), nullptr);
    CHECK(crashes.IsError());
    CHECK(TextOf(crashes).Contains("crash files"));
    CHECK_INTEGER(fake.HdcCalls().Count(), 4);
}

TEST_CASE(ToolLogReadPreservesIntegralDoublePid) {
    FakeDeveco fake("ToolLogPidFilter");
    REQUIRE(fake.IsReady());
    const char* const rules[] = {hilogRule};
    fake.SetHdcRules(RulesText(rules, 1).Data());
    const char* const requests[] = {R"({"processId":465})", R"({"processId":465.0})", R"({"processId":4.65e2})"};
    for (const char* request : requests) {
        const ToolResult result = CallTool(CreateLogReadTool(), request, &fake.Settings(), nullptr);
        REQUIRE(!result.IsError());
        CHECK(HilogCallContains(fake, " -P 465"));
    }
    const size_t calls = fake.HdcCalls().Count();
    CHECK(CallTool(CreateLogReadTool(), R"({"processId":465.5})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateLogReadTool(), R"({"processId":0.0})", &fake.Settings(), nullptr).IsError());
    CHECK_INTEGER(fake.HdcCalls().Count(), calls);
}

TEST_CASE(ToolLogReadDiscardsUnverifiedProcessOutput) {
    FakeDeveco fake("ToolLogChangedPid");
    REQUIRE(fake.IsReady());
    const char* const records[] = {
        R"({"match":"hilog","output":"2026-12-25 05:14:10.000 465 allowed\n2026-12-25 05:14:11.000 466 unrelated\n"})",
        R"({"match":"hilog","output":"2026-12-25 05:14:10.000 465x unrelated\n"})"
    };
    for (const char* record : records) {
        const char* const rules[] = {record};
        fake.SetHdcRules(RulesText(rules, 1).Data());
        const ToolResult result = CallTool(CreateLogReadTool(), R"({"processId":465})", &fake.Settings(), nullptr);
        REQUIRE(result.IsError());
        CHECK(!result.ToJson().Serialize().Contains("unrelated"));
    }
}

TEST_CASE(ToolLogReadDiscardsChangedPid) {
    FakeDeveco fake("ToolLogAfterPid");
    REQUIRE(fake.IsReady());
    const char* const changed[] = {
        R"({"match":"pidof","output":"465\n","uses":1})",
        R"({"match":"pidof","output":"466\n"})",
        hilogRule
    };
    fake.SetHdcRules(RulesText(changed, 3).Data());
    const ToolResult result = CallTool(CreateLogReadTool(), R"({"app":"com.example.demo"})", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("changed during log"));
    CHECK(!result.ToJson().Serialize().Contains("Demo: first"));
}

TEST_CASE(ToolLogReadMergesAllProcessBatches) {
    FakeDeveco fake("ToolLogBatches");
    REQUIRE(fake.IsReady());
    const char* const rules[] = {
        R"({"match":"pidof","output":"101 102 103 104 105 106\n"})",
        R"({"match":"-P 101,102,103,104,105","output":"2026-12-25 05:14:10\n2026-12-25 05:14:10.001 101 first\n2026-12-25 05:14:13.005 101 last\n"})",
        R"({"match":"-P 106","output":"2026-12-25 05:14:09.999 106 too early\n2026-12-25 05:14:12.000 106 middle\n"})"
    };
    fake.SetHdcRules(RulesText(rules, 3).Data());
    const char* const request = R"({"app":"com.example.demo","sinceSeconds":30,"limit":2})";
    const ToolResult result = CallTool(CreateLogReadTool(), request, &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    REQUIRE(data.Find("processIds") != nullptr);
    CHECK_INTEGER(data.Find("processIds")->Count(), 6);
    CHECK_INTEGER(data.GetInteger("matchCount"), 3);
    CHECK(data.GetBoolean("truncated"));
    const JsonValue* lines = data.Find("lines");
    REQUIRE(lines != nullptr && lines->Count() == 2);
    CHECK(lines->ItemAt(0).AsText().EndsWith("middle"));
    CHECK(lines->ItemAt(1).AsText().EndsWith("last"));
    CHECK(!HilogCallContains(fake, "date -d"));
    const char* const failing[] = {rules[0], rules[1], R"({"match":"-P 106","output":"[Fail]second batch failed"})"};
    fake.SetHdcRules(RulesText(failing, 3).Data());
    const ToolResult failed = CallTool(CreateLogReadTool(), request, &fake.Settings(), nullptr);
    CHECK(failed.IsError());
    CHECK(TextOf(failed).Contains("second batch failed"));
}

TEST_CASE(ToolLogReadReportsClippedSingleEntry) {
    FakeDeveco fake("ToolLogLongLine");
    REQUIRE(fake.IsReady());
    String line = "2026-12-25 05:14:10.000 465 Example: ";
    while (line.Length() < 1999) {
        line.AppendCharacter('a');
    }
    line.Append("\xE4\xB8\xAD");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "hilog");
    rule.SetText("output", line);
    const String rules = String("[") + deviceListRule + "," + rule.Serialize() + "]";
    fake.SetHdcRules(rules.Data());
    const ToolResult result = CallTool(CreateLogReadTool(), R"({"limit":1})", &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger("matchCount"), 1);
    CHECK(data.GetBoolean("truncated"));
    const JsonValue* lines = data.Find("lines");
    REQUIRE(lines != nullptr && lines->Count() == 1);
    CHECK(lines->ItemAt(0).AsText() == line.Substring(0, 1999) + " ...");
}

TEST_CASE(ToolCrashReadLimitsEveryDerivedField) {
    FakeDeveco fake("ToolCrashByteLimit");
    REQUIRE(fake.IsReady());
    String prefix = "Reason:visible\n";
    while (prefix.Length() < 499) {
        prefix.AppendCharacter('a');
    }
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "head -c 501 ");
    rule.SetText("output", prefix + "\xE4\xB8\xAD\nError name:outside\nError message:private\nStacktrace:\nat hidden\n");
    const String rules = String("[") + deviceListRule + "," + rule.Serialize() + "]";
    fake.SetHdcRules(rules.Data());
    const ToolResult result = CallTool(CreateCrashReadTool(),
        R"({"file":"jscrash-com.example.demo-100-20261225051133275.log","maximumBytes":500})", &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetText("reason") == "visible");
    CHECK(data.GetText("content") == prefix);
    CHECK(data.GetBoolean("truncated"));
    CHECK(data.Find("message") == nullptr);
    CHECK(data.Find("stack") == nullptr);
    CHECK(!TextOf(result).Contains("private"));
}

TEST_CASE(ToolCrashReadDistinguishesFileErrorsFromReportText) {
    FakeDeveco fake("ToolCrashReadStatus");
    REQUIRE(fake.IsReady());
    const char* const request = R"({"file":"jscrash-com.example.demo-100-20261225051133275.log"})";
    const char* const good[] = {
        R"({"match":"head -c","output":"Reason:No such file or directory\nError message:Permission denied\n","shellExitCode":0})"
    };
    fake.SetHdcRules(RulesText(good, 1).Data());
    const ToolResult result = CallTool(CreateCrashReadTool(), request, &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    CHECK(DataOf(result).GetText("reason") == "No such file or directory");
    const char* const denied[] = {R"({"match":"head -c","output":"head: Permission denied\n","shellExitCode":1})"};
    fake.SetHdcRules(RulesText(denied, 1).Data());
    const ToolResult failed = CallTool(CreateCrashReadTool(), request, &fake.Settings(), nullptr);
    CHECK(failed.IsError());
    CHECK(TextOf(failed).Contains("exit 1"));
    const char* const missing[] = {R"({"match":"head -c","output":"Reason:partial","rawCrashOutput":true})"};
    fake.SetHdcRules(RulesText(missing, 1).Data());
    const ToolResult unknown = CallTool(CreateCrashReadTool(), request, &fake.Settings(), nullptr);
    CHECK(unknown.IsError());
    CHECK(TextOf(unknown).Contains("verify"));
}

TEST_CASE(ToolCrashReadAppliesAppFilterToNamedFiles) {
    FakeDeveco fake("ToolCrashNamedFile");
    REQUIRE(fake.IsReady());
    const char* const rules[] = {crashTextRule};
    fake.SetHdcRules(RulesText(rules, 1).Data());
    const ToolResult other = CallTool(CreateCrashReadTool(),
        R"({"app":"com.example.demo","file":"jscrash-com.example.demo2-100-20261225051133275.log"})",
        &fake.Settings(), nullptr);
    CHECK(other.IsError());
    CHECK(TextOf(other).Contains("does not belong"));
    const JsonValue previous = fake.HdcCalls();
    for (size_t i = 0; i < previous.Count(); ++i) {
        CHECK(!CallLine(previous, i).Contains("head -c"));
    }
    const ToolResult child = CallTool(CreateCrashReadTool(),
        R"({"app":"com.example.demo","file":"jscrash-com.example.demo:worker-100-20261225051133275.log"})",
        &fake.Settings(), nullptr);
    REQUIRE(!child.IsError());
    CHECK_TEXT(DataOf(child).GetText("process").Data(), "com.example.demo:worker");
    const ToolResult exact = CallTool(CreateCrashReadTool(),
        R"({"app":"com.example.demo","file":"jscrash-com.example.demo-100-20261225051133275.log"})",
        &fake.Settings(), nullptr);
    REQUIRE(!exact.IsError());
    CHECK_TEXT(DataOf(exact).GetText("process").Data(), "com.example.demo");
}

TEST_CASE(ToolCrashRead) {
    FakeDeveco fake("ToolCrashRead");
    REQUIRE(fake.IsReady());
    const char* const listRules[] = {crashListRule};
    const String listText = RulesText(listRules, 1);
    fake.SetHdcRules(listText.Data());
    const ToolResult listResult = CallTool(CreateCrashReadTool(), "{}", &fake.Settings(), nullptr);
    CHECK(!listResult.IsError());
    CHECK_INTEGER(DataOf(listResult).GetInteger(String("count"), -1), 2);

    const char* const latestRules[] = {crashListRule, crashTextRule};
    const String latestText = RulesText(latestRules, 2);
    fake.SetHdcRules(latestText.Data());
    const ToolResult latestResult = CallTool(CreateCrashReadTool(), "{\"latest\":true}", &fake.Settings(), nullptr);
    CHECK(!latestResult.IsError());
    const JsonValue latestData = DataOf(latestResult);
    CHECK_TEXT(latestData.GetText(String("reason")).Data(), "Error");

    const char* const emptyRules[] = {
        "{\"match\":\"ls -t\",\"output\":\"\"}",
    };
    const String emptyText = RulesText(emptyRules, 1);
    fake.SetHdcRules(emptyText.Data());
    const ToolResult emptyResult = CallTool(CreateCrashReadTool(), "{\"latest\":true}", &fake.Settings(), nullptr);
    CHECK(emptyResult.IsError());
    CHECK_TEXT(TextOf(emptyResult).Data(), "There is no crash file.");

    const ToolResult badNameResult = CallTool(CreateCrashReadTool(), "{\"file\":\"../x\"}", &fake.Settings(), nullptr);
    CHECK(badNameResult.IsError());
    CHECK(TextOf(badNameResult).StartsWith(String("This is not the name of a crash file: ")));
}

}  // namespace HarmonyMcp
