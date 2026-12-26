#include "TestFramework.h"

#include "Adapters/DeviceLog.h"
#include "Adapters/HdcClient.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"

namespace HarmonyMcp {

namespace {

const char* const deviceListRule =
    "{\"match\":\"list targets\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\n\"}";

const char* const hilogOutput =
    "2026-12-25 05:14:10.000   465  1274 I A01234/Demo: first\\r\\n"
    "2026-12-25 05:14:17.983   465  1274 E A01234/Demo: Second\\r\\n"
    "more\\r\\n";

String LogRuleText(const char* header) {
    String rules = String("[") + String(deviceListRule) + String(",");
    rules.Append("{\"match\":\"hilog\",\"output\":\"");
    if (header != nullptr) {
        rules.Append(header);
    }
    rules.Append(hilogOutput);
    rules.Append("\"}]");
    return rules;
}

String LastShellCommand(const JsonValue& calls) {
    // Call line: "<serial> shell <command>"
    const String line = CallLine(calls, calls.Count() - 1);
    const size_t shellStart = line.IndexOf(String(" shell "));
    if (shellStart == String::notFound) {
        return line;
    }
    const String command = line.Substring(shellStart + String(" shell ").Length());
    const size_t marker = command.IndexOf("\necho harmonyMcpExit-");
    CHECK(marker != String::notFound && command.EndsWith("=$?"));
    return command.Substring(0, marker);
}

bool ReadWith(FakeDeveco& fake, const char* rulesJson, const LogQuery& query, LogAnswer& answer, String& problem) {
    fake.SetHdcRules(rulesJson);
    const HdcClient client(fake.Settings(), nullptr);
    String serial;
    if (!client.SelectDevice(String(), serial, problem)) {
        return false;
    }
    const DeviceLog deviceLog(client, serial);
    return deviceLog.Read(query, answer, problem);
}

}  // namespace

TEST_CASE(LogRead) {
    FakeDeveco fake("LogRead");
    REQUIRE(fake.IsReady());
    const String rules = LogRuleText(nullptr);

    LogQuery defaultQuery;
    LogAnswer answer;
    String problem;
    REQUIRE(ReadWith(fake, rules.Data(), defaultQuery, answer, problem));
    CHECK_INTEGER(answer.lines.Count(), 2u);
    CHECK(answer.lines[1].EndsWith(String("Second\nmore")));
    CHECK_TEXT(LastShellCommand(fake.HdcCalls()).Data(), "hilog -x -v year");

    LogQuery filtered;
    filtered.minimumLevel = String("warn");
    filtered.processIds.Push(465);
    filtered.processIds.Push(466);
    filtered.tag = String("Demo");
    filtered.applicationOnly = true;
    answer = LogAnswer();
    REQUIRE(ReadWith(fake, rules.Data(), filtered, answer, problem));
    CHECK_TEXT(
        LastShellCommand(fake.HdcCalls()).Data(),
        "hilog -x -v year -L W,E,F -t app -P 465,466 -T 'Demo'");

    LogQuery lowerCase;
    lowerCase.containedText = String("SECOND");
    answer = LogAnswer();
    REQUIRE(ReadWith(fake, rules.Data(), lowerCase, answer, problem));
    CHECK_INTEGER(answer.lines.Count(), 1u);
    CHECK_INTEGER(answer.matchCount, 1u);

    LogQuery limited;
    limited.limit = 1;
    answer = LogAnswer();
    REQUIRE(ReadWith(fake, rules.Data(), limited, answer, problem));
    REQUIRE(answer.lines.Count() == 1);
    CHECK(answer.lines[0].EndsWith(String("Second\nmore")));
    CHECK_INTEGER(answer.matchCount, 2u);
}

TEST_CASE(LogSince) {
    FakeDeveco fake("LogSince");
    REQUIRE(fake.IsReady());
    const String rules = LogRuleText("2026-12-25 05:14:15\\r\\n");
    LogQuery query;
    query.sinceSeconds = 60;
    LogAnswer answer;
    String problem;
    REQUIRE(ReadWith(fake, rules.Data(), query, answer, problem));
    CHECK_INTEGER(answer.lines.Count(), 1u);
    CHECK(answer.lines[0].EndsWith(String("Second\nmore")));
    CHECK(LastShellCommand(fake.HdcCalls()).Contains(String("date -d @$(( $(date +%s) - 60 ))")));

    const String badRules = LogRuleText("date: bad\\r\\n");
    LogAnswer badAnswer;
    String badProblem;
    CHECK(!ReadWith(fake, badRules.Data(), query, badAnswer, badProblem));
    CHECK(!badProblem.IsEmpty());
}

TEST_CASE(LogProblem) {
    FakeDeveco fake("LogProblem");
    REQUIRE(fake.IsReady());
    const String rules =
        String("[") + String(deviceListRule) + ",{\"match\":\"hilog\",\"output\":\"Invalid argument [CODE: -2]\\r\\n\"}]";
    LogQuery query;
    LogAnswer answer;
    String problem;
    CHECK(!ReadWith(fake, rules.Data(), query, answer, problem));
    CHECK(problem.StartsWith(String("hilog: ")));

    const String emptyRules = String("[") + String(deviceListRule) + ",{\"match\":\"hilog\",\"output\":\"\"}]";
    LogAnswer emptyAnswer;
    String emptyProblem;
    CHECK(ReadWith(fake, emptyRules.Data(), query, emptyAnswer, emptyProblem));
    CHECK_INTEGER(emptyAnswer.lines.Count(), 0u);
}

TEST_CASE(CrashNames) {
    CrashEntry entry;
    REQUIRE(ParseCrashName(String("cppcrash-com.example.demo-20020050-20261225051133275.log"), entry));
    CHECK_TEXT(entry.kind.Data(), "cppcrash");
    CHECK_TEXT(entry.processName.Data(), "com.example.demo");
    CHECK_TEXT(entry.time.Data(), "2026-12-25 05:11:33");

    CrashEntry dashed;
    REQUIRE(ParseCrashName(String("jscrash-com.a-b-100-20261225051133275.log"), dashed));
    CHECK_TEXT(dashed.processName.Data(), "com.a-b");

    CrashEntry other;
    CHECK(!ParseCrashName(String("readme.txt"), other));
    CHECK(!ParseCrashName(String("a-b.log"), other));
}

TEST_CASE(CrashText) {
    const String script =
        "Reason:Error\nError name:TypeError\nError message:planned crash\nStacktrace:\n"
        "    at build (entry/src/main/ets/pages/Index.ets:33:15)\n\nHiLog:\nx\n";
    const CrashReport scriptReport = ParseCrashText(script, 6000);
    CHECK_TEXT(scriptReport.reason.Data(), "Error");
    CHECK_TEXT(scriptReport.message.Data(), "TypeError: planned crash");
    REQUIRE(scriptReport.stack.Count() == 1);
    CHECK(scriptReport.stack[0].StartsWith(String("at build")));

    const String native =
        "Reason:Signal:SIGSEGV(SEGV_MAPERR)@0\nFault thread info:\nTid:1, Name:x\n"
        "#00 pc 1b9c /data/libentry.so\nRegisters:\n rax\n";
    const CrashReport nativeReport = ParseCrashText(native, 6000);
    CHECK_INTEGER(nativeReport.stack.Count(), 2u);

    const CrashReport shortReport = ParseCrashText(script, 10);
    CHECK_INTEGER(shortReport.content.Length(), 10u);
    CHECK(shortReport.isCut);
}

TEST_CASE(CrashList) {
    FakeDeveco fake("CrashList");
    REQUIRE(fake.IsReady());
    const String rules =
        String("[") + String(deviceListRule) + ",{\"match\":\"ls -t\",\"output\":"
        "\"jscrash-com.example.other-100-20261225051133275.log\\r\\n"
        "cppcrash-com.example.demo-20020050-20261225052133275.log\\r\\n"
        "other.txt\\r\\n\"}]";
    fake.SetHdcRules(rules.Data());
    const HdcClient client(fake.Settings(), nullptr);
    String serial;
    String problem;
    REQUIRE(client.SelectDevice(String(), serial, problem));
    const DeviceLog deviceLog(client, serial);
    Array<CrashEntry> entries;
    REQUIRE(deviceLog.ListCrashes(String(), entries, problem));
    CHECK_INTEGER(entries.Count(), 2u);
    Array<CrashEntry> filtered;
    REQUIRE(deviceLog.ListCrashes(String("com.example.demo"), filtered, problem));
    CHECK_INTEGER(filtered.Count(), 1u);
    CHECK_TEXT(filtered[0].kind.Data(), "cppcrash");

    const String deniedRules =
        String("[") + String(deviceListRule) + ",{\"match\":\"ls -t\",\"output\":\"ls: x: Permission denied\\r\\n\"}]";
    fake.SetHdcRules(deniedRules.Data());
    Array<CrashEntry> denied;
    CHECK(!deviceLog.ListCrashes(String(), denied, problem));
    CHECK(!problem.IsEmpty());
}

}  // namespace HarmonyMcp
