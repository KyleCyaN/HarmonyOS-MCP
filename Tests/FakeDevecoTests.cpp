#include "TestFramework.h"

#include "FakeDeveco.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/String.h"

namespace HarmonyMcp {

namespace {

ProcessResult RunFake(const String& program, const char* first, const char* second) {
    ProcessRequest request;
    request.program = program;
    if (first != nullptr) {
        request.arguments.Push(String(first));
    }
    if (second != nullptr) {
        request.arguments.Push(String(second));
    }
    return RunProcess(request);
}

}  // namespace

TEST_CASE(FakeToolAnswersByRule) {
    FakeDeveco fake("AnswersByRule");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"list targets\",\"output\":\"device\\n\",\"exitCode\":3},{\"match\":\"\",\"errorOutput\":\"other\"}]");

    const ProcessResult targets = RunFake(fake.Settings().HdcPath(), "list", "targets");
    CHECK_INTEGER(targets.exitCode, 3u);
    CHECK_TEXT(targets.output.Data(), "device\n");

    const ProcessResult version = RunFake(fake.Settings().HdcPath(), "version", nullptr);
    CHECK_INTEGER(version.exitCode, 0u);
    CHECK_TEXT(version.errorOutput.Data(), "other");

    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == static_cast<size_t>(2));
    CHECK_TEXT(calls.ItemAt(0).GetText("line").Data(), "list targets");
    CHECK_INTEGER(calls.ItemAt(1).GetInteger("rule", -1), 1);
}

TEST_CASE(FakeToolLimitsUses) {
    FakeDeveco fake("LimitsUses");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules("[{\"match\":\"state\",\"uses\":1,\"output\":\"first\"},{\"match\":\"state\",\"output\":\"second\"}]");

    const ProcessResult first = RunFake(fake.Settings().EmulatorPath(), "state", nullptr);
    CHECK_TEXT(first.output.Data(), "first");
    const ProcessResult second = RunFake(fake.Settings().EmulatorPath(), "state", nullptr);
    CHECK_TEXT(second.output.Data(), "second");
    const ProcessResult third = RunFake(fake.Settings().EmulatorPath(), "state", nullptr);
    CHECK_TEXT(third.output.Data(), "second");
}

TEST_CASE(FakeToolWithoutRule) {
    FakeDeveco fake("WithoutRule");
    REQUIRE(fake.IsReady());
    const ProcessResult result = RunFake(fake.Settings().NodePath(), "x", nullptr);
    CHECK_INTEGER(result.exitCode, 97u);
    CHECK_TEXT(result.errorOutput.Data(), "no rule");
}

TEST_CASE(FakeToolWritesFile) {
    FakeDeveco fake("WritesFile");
    REQUIRE(fake.IsReady());
    const String targetPath = JoinPath(fake.ScratchDirectory(), String("Written\\result.txt"));
    JsonValue writeFile = JsonValue::NewObject();
    writeFile.SetText("path", targetPath);
    writeFile.SetText("content", "done");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "write");
    rule.Set("writeFile", writeFile);
    JsonValue rules = JsonValue::NewArray();
    rules.Push(rule);
    const String rulesJson = rules.Serialize();
    fake.SetHdcRules(rulesJson.Data());

    const ProcessResult result = RunFake(fake.Settings().HdcPath(), "write", nullptr);
    CHECK_INTEGER(result.exitCode, 0u);
    String content;
    uint32_t systemError = 0;
    CHECK(ReadWholeFile(targetPath, 1024, content, systemError));
    CHECK_TEXT(content.Data(), "done");
}

}  // namespace HarmonyMcp
