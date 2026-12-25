#include "TestFramework.h"

#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "FakeDeveco.h"
#include "Mcp/Tool.h"
#include "ToolTestSupport.h"
#include "Tools/TestRunTool.h"

namespace HarmonyMcp {

namespace {

void AddRule(JsonValue& rules, const char* match, const String& output, int64_t uses = 0) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), output);
    if (uses > 0) {
        rule.SetInteger(String("uses"), uses);
    }
    rules.Push(Move(rule));
}

void MakeDirectory(const String& path) {
    uint32_t systemError = 0;
    (void)CreateDirectories(path, systemError);
}

void WriteTextFile(const String& path, const String& content) {
    uint32_t systemError = 0;
    (void)CreateDirectories(ParentOf(path), systemError);
    (void)WriteWholeFile(path, content, systemError);
}

// The result text of "aa test" for one passed case.
String DevicePassOutput() {
    return String("OHOS_REPORT_STATUS: class=S\n"
                  "OHOS_REPORT_STATUS: test=ok\n"
                  "OHOS_REPORT_STATUS_CODE: 1\n"
                  "OHOS_REPORT_STATUS: class=S\n"
                  "OHOS_REPORT_STATUS: test=ok\n"
                  "OHOS_REPORT_STATUS_CODE: 0\n"
                  "OHOS_REPORT_RESULT: stream=Tests run: 1, Failure: 0, Error: 0, Pass: 1, Ignore: 0\n"
                  "TestFinished-ResultCode: 0\n");
}

// Rules in the documented order: device list, install, aa test.
JsonValue DeviceHdcRules(const char* testOutput) {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    AddRule(rules, "mkdir -p", String());
    AddRule(rules, "file send", String("FileTransfer finish"));
    AddRule(rules, "bm install", String("install bundle successfully."));
    AddRule(rules, "rm -rf", String());
    AddRule(rules, "aa test", String(testOutput));
    AddRule(rules, "", String());
    return rules;
}

String BundleNameOf(const String& directory) {
    ProjectModel project;
    String problem;
    if (!LoadProject(directory, project, problem)) {
        return String();
    }
    return project.bundleName;
}

String DeviceTestModuleJson5() {
    return String("{\"module\":{\"name\":\"entry_test\",\"type\":\"feature\"}}");
}

void MakeDeviceTestProject(const String& directory) {
    MakeDirectory(JoinPath(directory, String("oh_modules")));
    WriteTextFile(JoinPath(directory, String("entry\\src\\ohosTest\\module.json5")), DeviceTestModuleJson5());
    WriteTextFile(JoinPath(directory, String("entry\\build\\default\\outputs\\default\\entry-default-unsigned.hap")),
                  String("data"));
    WriteTextFile(JoinPath(directory, String("entry\\build\\default\\outputs\\ohosTest\\entry-ohosTest-unsigned.hap")),
                  String("test"));
}

void PrepareLocalProject(const String& directory) {
    MakeDirectory(JoinPath(directory, String("entry\\src\\test")));
    MakeDirectory(JoinPath(directory, String("oh_modules")));
}

JsonValue LocalArguments(const String& directory) {
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), directory);
    arguments.SetText(String("where"), String("local"));
    return arguments;
}

JsonValue DeviceArguments(const String& directory) {
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), directory);
    arguments.SetText(String("where"), String("device"));
    return arguments;
}

JsonValue LocalArgumentsWithCases(const String& directory) {
    JsonValue arguments = LocalArguments(directory);
    JsonValue cases = JsonValue::NewArray();
    cases.Push(JsonValue::FromText(String("A")));
    cases.Push(JsonValue::FromText(String("B#c")));
    arguments.Set(String("cases"), Move(cases));
    return arguments;
}

bool HasNodeCallContaining(const JsonValue& calls, const char* text) {
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).Contains(String(text))) {
            return true;
        }
    }
    return false;
}

bool HasHdcCallContaining(const JsonValue& calls, const char* text) {
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (calls.ItemAt(i).GetText(String("line")).Contains(String(text))) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE(TestRunLocalWithoutResult) {
    FakeDeveco fake("TestRunLocalWithoutResult");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "TestRunLocal");
    REQUIRE(!directory.IsEmpty());
    PrepareLocalProject(directory);
    fake.SetNodeRules(
        "[{\"match\":\" test \",\"output\":\"> hvigor BUILD SUCCESSFUL in 1 s 5 ms\\n\"}]");

    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(), LocalArgumentsWithCases(directory).Serialize().Data(),
                                       &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->GetText(String("problem")).Data(), "hvigor wrote no test result.");
    const JsonValue calls = fake.NodeCalls();
    CHECK_INTEGER(calls.Count(), 1);
    CHECK(HasNodeCallContaining(calls, "module=entry"));
    CHECK(HasNodeCallContaining(calls, "coverage=false"));
    CHECK(HasNodeCallContaining(calls, "scope=A,B#c"));
}

TEST_CASE(TestRunLocalBuildError) {
    FakeDeveco fake("TestRunLocalBuildError");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "TestRunLocalBuild");
    REQUIRE(!directory.IsEmpty());
    PrepareLocalProject(directory);
    fake.SetNodeRules(
        "[{\"match\":\" test \",\"exitCode\":255,"
        "\"errorOutput\":\"> hvigor ERROR: 10505001 ArkTS Compiler Error\\nError Message: Type 'number' is not assignable to type 'string'. At File: F:/P/Index.ets:9:47\\n> hvigor ERROR: BUILD FAILED in 9 s 393 ms \\n\"}]");

    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(), LocalArguments(directory).Serialize().Data(),
                                       &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->GetText(String("step")).Data(), "build");
    const JsonValue* problems = jobResult->Find(String("problems"));
    REQUIRE(problems != nullptr);
    CHECK(problems->Count() >= 1);
}

TEST_CASE(TestRunDevice) {
    FakeDeveco fake("TestRunDevice");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "TestRunDevice");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());
    fake.SetNodeRules("[{\"match\":\"assembleHap\",\"output\":\"> hvigor BUILD SUCCESSFUL in 1 s 5 ms\\n\"}]");
    fake.SetHdcRules(DeviceHdcRules(DevicePassOutput().Data()).Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(), DeviceArguments(directory).Serialize().Data(),
                                       &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_INTEGER(jobResult->GetInteger(String("passed")), 1);
    const JsonValue nodeCalls = fake.NodeCalls();
    bool foundTestBuild = false;
    for (size_t i = 0; i < nodeCalls.Count(); ++i) {
        if (CallLine(nodeCalls, i).Contains(String("module=entry@ohosTest"))) {
            foundTestBuild = true;
        }
    }
    CHECK(foundTestBuild);
    CHECK(HasHdcCallContaining(fake.HdcCalls(),
                               "aa test -b com.example.sample -m entry_test -s unittest OpenHarmonyTestRunner -s timeout 15000"));
}

TEST_CASE(TestRunDeviceFailure) {
    FakeDeveco fake("TestRunDeviceFailure");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "TestRunDeviceFailure");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());
    const String failingOutput =
        "OHOS_REPORT_STATUS: class=S\n"
        "OHOS_REPORT_STATUS: test=ok\n"
        "OHOS_REPORT_STATUS_CODE: 1\n"
        "OHOS_REPORT_STATUS: stream=Error in ok, expected 1\n"
        "OHOS_REPORT_STATUS: class=S\n"
        "OHOS_REPORT_STATUS: test=ok\n"
        "OHOS_REPORT_STATUS_CODE: -2\n"
        "OHOS_REPORT_RESULT: stream=Tests run: 1, Failure: 1, Error: 0, Pass: 0, Ignore: 0\n"
        "TestFinished-ResultCode: 0\n";
    fake.SetNodeRules("[{\"match\":\"assembleHap\",\"output\":\"> hvigor BUILD SUCCESSFUL in 1 s 5 ms\\n\"}]");
    fake.SetHdcRules(DeviceHdcRules(failingOutput.Data()).Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(), DeviceArguments(directory).Serialize().Data(),
                                       &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->GetText(String("step")).Data(), "test");
    CHECK_TEXT(jobResult->GetText(String("problem")).Data(), "1 of 1 cases failed.");
}

TEST_CASE(TestRunChecks) {
    FakeDeveco fake("TestRunChecks");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "TestRunChecks");
    REQUIRE(!directory.IsEmpty());

    JobManager jobs;
    const ToolResult noTests = CallTool(CreateTestRunTool(), LocalArguments(directory).Serialize().Data(),
                                        &fake.Settings(), &jobs);
    CHECK(noTests.IsError());
    CHECK_TEXT(TextOf(noTests).Data(), "No module has a directory src/test.");

    PrepareLocalProject(directory);
    JsonValue badCaseArguments = LocalArguments(directory);
    JsonValue badCases = JsonValue::NewArray();
    badCases.Push(JsonValue::FromText(String("a b")));
    badCaseArguments.Set(String("cases"), Move(badCases));
    const ToolResult invalidCase = CallTool(CreateTestRunTool(), badCaseArguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(invalidCase.IsError());
    CHECK_TEXT(TextOf(invalidCase).Data(), "The name of the case is not valid: a b");

    JsonValue unknownModuleArguments = LocalArguments(directory);
    unknownModuleArguments.SetText(String("module"), String("other"));
    const ToolResult unknownModule = CallTool(CreateTestRunTool(), unknownModuleArguments.Serialize().Data(),
                                              &fake.Settings(), &jobs);
    CHECK(unknownModule.IsError());
    CHECK_TEXT(TextOf(unknownModule).Data(), "The project has no module named other.");
}

}  // namespace HarmonyMcp
