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
    return calls.Count() > 0 && CallLine(calls, calls.Count() - 1).Contains(String(text));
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
