#include "TestFramework.h"

#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "FakeDeveco.h"
#include "FakePortOwner.h"
#include "Mcp/Tool.h"
#include "ToolTestSupport.h"
#include "Tools/TestRunTool.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

void AddRule(JsonValue& rules, const char* match, const String& output, int64_t uses = 0, int64_t delay = 0) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), output);
    if (uses > 0) {
        rule.SetInteger(String("uses"), uses);
    }
    if (delay > 0) {
        rule.SetInteger("delayMilliseconds", delay);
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

const char* const deviceBuildRules =
    R"([{"match":"assembleHap","output":"> hvigor UP-TO-DATE :entry@default:PackageHap \n> hvigor UP-TO-DATE :entry@ohosTest:PackageHap \n> hvigor BUILD SUCCESSFUL in 1 s 5 ms\n"}])";

JsonValue DeviceHdcRules(const char* testOutput, const char* delayedCommand = nullptr, const char* firstTest = nullptr,
                         int64_t testDelay = 0) {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    AddRule(rules, "aa force-stop", "force stop process successfully.");
    if (delayedCommand) {
        JsonValue delayed = JsonValue::NewObject();
        delayed.SetText("match", delayedCommand);
        delayed.SetInteger("delayMilliseconds", 15000);
        rules.Push(Move(delayed));
    }
    AddRule(rules, "mkdir /data/local/tmp/harmonyMcp-", String());
    AddRule(rules, "file send", String("FileTransfer finish"));
    AddRule(rules, "bm install", String("install bundle successfully."));
    AddRule(rules, "rm -rf", String());
    if (firstTest) {
        AddRule(rules, "aa test", firstTest, 1, testDelay);
    }
    AddRule(rules, "aa test", String(testOutput), 0, testDelay);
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

const FakeDeveco* watchedTestDevice = nullptr;

PortOwner ReplacedDuringTest(uint16_t port) {
    PortOwner owner = FakeLocalPortOwner(port);
    if (watchedTestDevice && HasHdcCallContaining(watchedTestDevice->HdcCalls(), "aa test")) {
        ++owner.processId;
    }
    return owner;
}

}  // namespace

TEST_CASE(TestRunLocalRejectsStaleOrContradictoryReport) {
    FakeDeveco fake("TestRunLocalReports");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Reports");
    PrepareLocalProject(directory);
    const String file = JoinPath(directory, "entry\\.test\\default\\intermediates\\test\\coverage_data\\test_result.txt");
    const String passed = "class=Suite\ntest=ok\nresult=Success\nTests run: 1, Failure: 0, Error: 0, Pass: 1, Ignore: 0\n";
    WriteTextFile(file, passed);
    const String args = LocalArguments(directory).Serialize();
    JobManager jobs;
    fake.SetNodeRules(R"json([{"match":" test ","output":"BUILD SUCCESSFUL in 1s"}])json");
    const HANDLE held = CreateFileW(WideString(file).Data(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(held != INVALID_HANDLE_VALUE);
    const ToolResult blocked = CallTool(CreateTestRunTool(), args.Data(), &fake.Settings(), &jobs);
    CloseHandle(held);
    CHECK(blocked.IsError());
    CHECK(TextOf(blocked).Contains("Cannot remove"));
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    CHECK(CallTool(CreateTestRunTool(), args.Data(), &fake.Settings(), &jobs).IsError());
    CHECK(!FileExists(file));

    JsonValue write = JsonValue::NewObject();
    write.SetText("path", file);
    write.SetText("content", passed);
    for (int code = 0; code <= 1; ++code) {
        JsonValue rule = JsonValue::NewObject();
        rule.SetText("match", " test ");
        rule.SetInteger("exitCode", code);
        rule.Set("writeFile", write);
        JsonValue rules = JsonValue::NewArray();
        rules.Push(rule);
        fake.SetNodeRules(rules.Serialize().Data());
        const ToolResult answer = CallTool(CreateTestRunTool(), args.Data(), &fake.Settings(), &jobs);
        CHECK(answer.IsError() == (code != 0));
    }
}

TEST_CASE(TestRunLocalRejectsFailedBuildWithPassingReport) {
    FakeDeveco fake("TestRunLocalFailedBuild");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "FailedBuild");
    REQUIRE(!directory.IsEmpty());
    PrepareLocalProject(directory);
    const String file = JoinPath(directory, "entry\\.test\\default\\intermediates\\test\\coverage_data\\test_result.txt");
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", file);
    write.SetText("content", "class=Suite\ntest=ok\nresult=Success\nTests run: 1, Failure: 0, Error: 0, Pass: 1, Ignore: 0\n");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", " test ");
    rule.SetInteger("exitCode", 0);
    rule.SetText("output", "> hvigor BUILD SUCCESSFUL in 1 s\n");
    rule.SetText("errorOutput", "> hvigor ERROR: BUILD FAILED in 2 s\n");
    rule.Set("writeFile", Move(write));
    JsonValue rules = JsonValue::NewArray();
    rules.Push(Move(rule));
    fake.SetNodeRules(rules.Serialize().Data());

    JobManager jobs;
    const ToolResult answer = CallTool(CreateTestRunTool(), LocalArguments(directory).Serialize().Data(), &fake.Settings(), &jobs);
    REQUIRE(FileExists(file));
    CHECK(answer.IsError());
    CHECK_TEXT(DataOf(answer).GetText("state").Data(), "failed");
}

TEST_CASE(TestRunLocalRechecksMappingAfterDependencies) {
    FakeDeveco fake("TestRunModuleChange");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "MoveEntry");
    REQUIRE(!directory.IsEmpty());
    MakeDirectory(JoinPath(directory, "entry\\src\\test"));
    MakeDirectory(JoinPath(directory, "moved\\src\\test"));
    const String report = JoinPath(directory, "entry\\.test\\default\\intermediates\\test\\coverage_data\\test_result.txt");
    WriteTextFile(report, "keep this old report");
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", JoinPath(directory, "build-profile.json5"));
    write.SetText("content", R"({"app":{},"modules":[{"name":"entry","srcPath":"./moved"}]})");
    JsonValue install = JsonValue::NewObject();
    install.SetText("match", "install --all");
    install.Set("writeFile", Move(write));
    JsonValue rules = JsonValue::NewArray();
    rules.Push(Move(install));
    fake.SetNodeRules(rules.Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(), LocalArguments(directory).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("module changed"));
    CHECK_INTEGER(fake.NodeCalls().Count(), 1);
    CHECK(HasNodeCallContaining(fake.NodeCalls(), "install --all"));
    String content;
    uint32_t error = 0;
    REQUIRE(ReadWholeFile(report, 100, content, error));
    CHECK_TEXT(content.Data(), "keep this old report");
}

TEST_CASE(TestRunLocalRestrictsProductWithoutProductList) {
    FakeDeveco fake("TestRunProduct");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "NoProducts");
    REQUIRE(!directory.IsEmpty());
    PrepareLocalProject(directory);
    WriteTextFile(JoinPath(directory, "build-profile.json5"), R"({"app":{},"modules":[{"name":"entry","srcPath":"./entry"}]})");
    const String other = JoinPath(directory, "other\\intermediates\\test\\coverage_data\\test_result.txt");
    WriteTextFile(other, "keep");
    REQUIRE(FileExists(other));
    JobManager jobs;
    JsonValue arguments = LocalArguments(directory);
    const char* const invalid[] = {".", "..", "..\\..\\other", "../../other", "a/b", "a\\b", "D:folder", "bad.", "bad ", "x?", "nul", "COM2.log"};
    for (const char* name : invalid) {
        arguments.SetText("product", name);
        const ToolResult result = CallTool(CreateTestRunTool(), arguments.Serialize().Data(), &fake.Settings(), &jobs);
        CHECK(result.IsError());
        CHECK(TextOf(result).Contains("single valid directory"));
    }
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    CHECK(FileExists(other));

    // Valid custom products must still work in projects without an explicit product list.
    arguments.SetText("product", "release-1.2");
    fake.SetNodeRules(R"([{"match":" test ","output":"BUILD SUCCESSFUL in 1s"}])");
    (void)CallTool(CreateTestRunTool(), arguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(HasNodeCallContaining(fake.NodeCalls(), "product=release-1.2"));
}

TEST_CASE(TestRunLocalRejectsLinkedReport) {
    FakeDeveco fake("TestRunLinkedFile");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "LinkedFile");
    REQUIRE(!directory.IsEmpty());
    PrepareLocalProject(directory);
    const String file = JoinPath(directory, "entry\\.test\\default\\intermediates\\test\\coverage_data\\test_result.txt");
    const String other = JoinPath(directory, "other.txt");
    WriteTextFile(other, "keep");
    MakeDirectory(ParentOf(file));
    REQUIRE(CreateHardLinkW(WideString(file).Data(), WideString(other).Data(), nullptr));
    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(), LocalArguments(directory).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("linked"));
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    CHECK(FileExists(file));
    CHECK(FileExists(other));
}

TEST_CASE(TestRunLocalDoesNotFollowRedirectedReportDirectory) {
    FakeDeveco fake("TestRunRedirect");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Redirect");
    REQUIRE(!directory.IsEmpty());
    PrepareLocalProject(directory);
    const String link = JoinPath(directory, "entry\\.test");
    const String other = JoinPath(fake.Settings().projectRoots[0], "OtherProject");
    const String report = JoinPath(other, "default\\intermediates\\test\\coverage_data\\test_result.txt");
    WriteTextFile(report, "keep");
    REQUIRE(FileExists(report));
    const DWORD flags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (!CreateSymbolicLinkW(WideString(link).Data(), WideString(other).Data(), flags)) {
        // Non-elevated Windows without Developer Mode cannot create test symlinks.
        const DWORD error = GetLastError();
        CHECK(error == ERROR_PRIVILEGE_NOT_HELD || error == ERROR_INVALID_PARAMETER || error == ERROR_ACCESS_DENIED);
        return;
    }
    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(), LocalArguments(directory).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("redirected"));
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    CHECK(FileExists(report));
    uint32_t error = 0;
    CHECK(RemoveEmptyDirectory(link, error));
}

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

TEST_CASE(TestRunLocalRequiresEveryRequestedSelector) {
    FakeDeveco fake("TestRunScopes");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Scope");
    REQUIRE(!directory.IsEmpty());
    PrepareLocalProject(directory);
    const String file = JoinPath(directory, "entry\\.test\\default\\intermediates\\test\\coverage_data\\test_result.txt");
    const String args = LocalArgumentsWithCases(directory).Serialize();
    JobManager jobs;
    const char* const reports[] = {
        "class=A.Child\ntest=ok\nresult=Success\nclass=B\ntest=c\nresult=Success\nTests run: 2\n",
        "class=Another\ntest=ok\nresult=Success\nclass=B\ntest=c\nresult=Success\nTests run: 2\n",
        "class=A\ntest=c\nresult=Success\nclass=B\ntest=cc\nresult=Success\nTests run: 2\n",
        "class=A\ntest=ok\nresult=Success\nclass=B\ntest=c\nresult=Ignored\nTests run: 2\n"
    };
    for (size_t i = 0; i < sizeof(reports) / sizeof(reports[0]); ++i) {
        JsonValue write = JsonValue::NewObject();
        write.SetText("path", file);
        write.SetText("content", reports[i]);
        JsonValue rule = JsonValue::NewObject();
        rule.SetText("match", " test ");
        rule.Set("writeFile", Move(write));
        JsonValue rules = JsonValue::NewArray();
        rules.Push(Move(rule));
        fake.SetNodeRules(rules.Serialize().Data());
        const ToolResult result = CallTool(CreateTestRunTool(), args.Data(), &fake.Settings(), &jobs);
        CHECK(result.IsError() == (i != 0));
        if (i != 0) {
            const JsonValue data = DataOf(result);
            REQUIRE(data.Find("result") != nullptr);
            const JsonValue* missing = data.Find("result")->Find("missingCases");
            REQUIRE(missing && missing->Count() == 1);
            CHECK_TEXT(missing->ItemAt(0).AsText().Data(), i == 1 ? "A" : "B#c");
        }
    }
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
    fake.SetNodeRules(deviceBuildRules);
    fake.SetHdcRules(DeviceHdcRules(DevicePassOutput().Data()).Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(FakeLocalPortOwner), DeviceArguments(directory).Serialize().Data(),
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

TEST_CASE(TestRunDeviceUsesProductBundleAndNeverRetriesAReport) {
    FakeDeveco fake("TestRunProductBundle");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Product");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    WriteTextFile(JoinPath(directory, "build-profile.json5"),
        R"({"app":{"products":[{"name":"default","bundleName":"com.example.product"}]},"modules":[{"name":"entry","srcPath":"./entry","targets":[{"name":"default"}]}]})");
    fake.SetNodeRules(deviceBuildRules);
    const String output = DevicePassOutput().Replace("test=ok", "test=case_10106102");
    fake.SetHdcRules(DeviceHdcRules(output.Data()).Serialize().Data());
    JobManager jobs;
    CHECK(!CreateTestRunTool()->Describe().idempotent);
    const ToolResult result = CallTool(CreateTestRunTool(FakeLocalPortOwner), DeviceArguments(directory).Serialize().Data(),
                                       &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    const JsonValue calls = fake.HdcCalls();
    CHECK(HasHdcCallContaining(calls, "aa force-stop 'com.example.product'"));
    CHECK(HasHdcCallContaining(calls, "aa test -b com.example.product "));
    CHECK(!HasHdcCallContaining(calls, "com.example.sample"));
    CHECK(!HasHdcCallContaining(calls, "dircFling"));
}

TEST_CASE(TestRunDeviceLockRetrySharesTimeout) {
    FakeDeveco fake("TestRetryBudget");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RetryBudget");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    fake.SetNodeRules(deviceBuildRules);
    const char* locked = "error: failed to start ability.\nError Code:10106102  Error Message:locked";
    fake.SetHdcRules(DeviceHdcRules(DevicePassOutput().Data(), nullptr, locked, 1200).Serialize().Data());
    JobManager jobs;
    ToolContext context;
    context.configuration = &fake.Settings();
    context.jobs = &jobs;
    JsonValue args = DeviceArguments(directory);
    // Use a shorter internal limit than the public schema's minimum. Each
    // attempt fits the budget individually, but the pair cannot both fit.
    args.SetInteger("timeoutSeconds", 2);
    const ToolResult result = CreateTestRunTool(FakeLocalPortOwner)->Execute(args, context);
    CHECK(result.IsError());
    CHECK(HasHdcCallContaining(fake.HdcCalls(), "dircFling"));
    CHECK(TextOf(result).Contains("did not answer within"));
}

TEST_CASE(TestRunDeviceChecksOwnerBeforeRetryAndCleanup) {
    const char* const locked = "error: failed to start ability.\nError Code:10106102  Error Message:locked";
    const char* const scenarios[] = {"TestRetryLocked", "TestRetryReplaced", "TestCleanupReplaced"};
    for (size_t step = 0; step < 3; ++step) {
        FakeDeveco fake(scenarios[step]);
        REQUIRE(fake.IsReady());
        const String directory = CreateSampleProject(fake, "Entry");
        REQUIRE(!directory.IsEmpty());
        MakeDeviceTestProject(directory);
        fake.SetNodeRules(deviceBuildRules);
        const char* first = step == 2 ? "[Fail] disconnected" : locked;
        fake.SetHdcRules(DeviceHdcRules(DevicePassOutput().Data(), nullptr, first).Serialize().Data());
        JobManager jobs;
        watchedTestDevice = step == 0 ? nullptr : &fake;
        const ToolResult result = CallTool(CreateTestRunTool(ReplacedDuringTest), DeviceArguments(directory).Serialize().Data(),
                                           &fake.Settings(), &jobs);
        watchedTestDevice = nullptr;
        CHECK(result.IsError() == (step != 0));
        const JsonValue calls = fake.HdcCalls();
        CHECK(HasHdcCallContaining(calls, "aa test"));
        CHECK(HasHdcCallContaining(calls, "dircFling") == (step == 0));
        if (step != 0) {
            CHECK(TextOf(result).Contains("changed"));
            REQUIRE(calls.Count() > 0);
            CHECK(CallLine(calls, calls.Count() - 1).Contains("aa test"));
        }
        if (step == 2) {
            CHECK(TextOf(result).Contains("cleanupProblem"));
        }
    }
}

TEST_CASE(TestRunDeviceRejectsMissingFailedCase) {
    FakeDeveco fake("TestRunDeviceIncomplete");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Incomplete");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    fake.SetNodeRules(deviceBuildRules);
    const String output = DevicePassOutput().Replace("Tests run: 1, Failure: 0", "Tests run: 2, Failure: 1");
    fake.SetHdcRules(DeviceHdcRules(output.Data()).Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(FakeLocalPortOwner), DeviceArguments(directory).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("summary does not match"));
}

TEST_CASE(TestRunDeviceRejectsPartialScopeAndFailedSuiteCleanup) {
    FakeDeveco fake("TestRunDeviceScope");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Scope");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    fake.SetNodeRules(deviceBuildRules);
    fake.SetHdcRules(DeviceHdcRules(DevicePassOutput().Data()).Serialize().Data());
    JobManager jobs;
    JsonValue args = DeviceArguments(directory);
    JsonValue cases = JsonValue::NewArray();
    cases.Push(JsonValue::FromText("S#ok"));
    cases.Push(JsonValue::FromText("S#missing"));
    cases.Push(JsonValue::FromText("Other"));
    args.Set("cases", Move(cases));
    const ToolResult missing = CallTool(CreateTestRunTool(FakeLocalPortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(missing.IsError());
    const JsonValue data = DataOf(missing);
    REQUIRE(data.Find("result") && data.Find("result")->Find("missingCases"));
    CHECK_TEXT(data.Find("result")->Find("missingCases")->Serialize().Data(), R"(["S#missing","Other"])");
    const String output = DevicePassOutput().Replace("OHOS_REPORT_RESULT:",
        "OHOS_REPORT_STATUS: suiteconsuming=2\nOHOS_REPORT_STATUS: failure, error in afterAll function\nOHOS_REPORT_RESULT:");
    fake.SetHdcRules(DeviceHdcRules(output.Data()).Serialize().Data());
    const ToolResult hook = CallTool(CreateTestRunTool(FakeLocalPortOwner), DeviceArguments(directory).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(hook.IsError());
    CHECK(TextOf(hook).Contains("afterAll"));
}

TEST_CASE(TestRunDeviceRejectsInvalidMetadataBeforeAnyCommand) {
    FakeDeveco fake("TestRunDeviceMetadata");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Metadata");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    JobManager jobs;
    const String args = DeviceArguments(directory).Serialize();
    WriteTextFile(JoinPath(directory, "entry\\src\\ohosTest\\module.json5"), R"({"module":{"name":"entry invalid"}})");
    CHECK(CallTool(CreateTestRunTool(FakeLocalPortOwner), args.Data(), &fake.Settings(), &jobs).IsError());
    WriteTextFile(JoinPath(directory, "entry\\src\\ohosTest\\module.json5"), DeviceTestModuleJson5());
    WriteTextFile(JoinPath(directory, "AppScope\\app.json5"), R"({"app":{"bundleName":"com.example.invalid name"}})");
    CHECK(CallTool(CreateTestRunTool(FakeLocalPortOwner), args.Data(), &fake.Settings(), &jobs).IsError());
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
}

TEST_CASE(TestRunDeviceRejectsReplacedApplicationAfterTestBuild) {
    FakeDeveco fake("TestRunDeviceChangedPackage");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Packages");
    REQUIRE(!directory.IsEmpty());
    MakeDeviceTestProject(directory);
    JsonValue change = JsonValue::NewObject();
    change.SetText("path", JoinPath(directory, "entry\\build\\default\\outputs\\default\\entry-default-unsigned.hap"));
    change.SetText("content", "replacement");
    JsonValue testBuild = JsonValue::NewObject();
    testBuild.SetText("match", "module=entry@ohosTest");
    testBuild.SetText("output", "> hvigor UP-TO-DATE :entry@ohosTest:PackageHap \n> hvigor BUILD SUCCESSFUL in 1 s 5 ms\n");
    testBuild.Set("writeFile", Move(change));
    JsonValue rules = JsonValue::NewArray();
    rules.Push(Move(testBuild));
    AddRule(rules, "assembleHap", "> hvigor UP-TO-DATE :entry@default:PackageHap \n> hvigor BUILD SUCCESSFUL in 1 s 5 ms\n");
    fake.SetNodeRules(rules.Serialize().Data());
    fake.SetHdcRules(DeviceHdcRules(DevicePassOutput().Data()).Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(FakeLocalPortOwner), DeviceArguments(directory).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("package changed"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "aa force-stop"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "file send"));
}

TEST_CASE(TestRunDeviceCancellationStopsOnlyDispatchedTests) {
    for (int step = 0; step < 2; ++step) {
        const bool running = step == 1;
        const char* delayed = running ? "aa test" : "bm install";
        FakeDeveco fake(running ? "TestRunCancelTest" : "TestRunCancelInstall");
        REQUIRE(fake.IsReady());
        const String directory = CreateSampleProject(fake, "Cancel");
        REQUIRE(!directory.IsEmpty());
        MakeDeviceTestProject(directory);
        fake.SetNodeRules(deviceBuildRules);
        fake.SetHdcRules(DeviceHdcRules(DevicePassOutput().Data(), delayed).Serialize().Data());
        JobManager jobs;
        JsonValue args = DeviceArguments(directory);
        args.SetInteger("waitSeconds", 0);
        const String id = DataOf(CallTool(CreateTestRunTool(FakeLocalPortOwner), args.Serialize().Data(), &fake.Settings(), &jobs)).GetText("jobId");
        REQUIRE(!id.IsEmpty());
        for (int i = 0; i < 500 && !jobs.WaitForFinish(id, 10, nullptr); ++i) {
            if (HasHdcCallContaining(fake.HdcCalls(), delayed)) {
                break;
            }
        }
        REQUIRE(HasHdcCallContaining(fake.HdcCalls(), delayed));
        REQUIRE(jobs.Cancel(id));
        JobSnapshot snapshot;
        REQUIRE(jobs.Snapshot(id, snapshot, 5000));
        CHECK(snapshot.state == JobState::Cancelled);
        CHECK(snapshot.result.Find("cleanupProblem") == nullptr);
        const JsonValue calls = fake.HdcCalls();
        int stops = 0;
        for (size_t i = 0; i < calls.Count(); ++i) {
            if (CallLine(calls, i).Contains("aa force-stop 'com.example.sample'")) {
                ++stops;
            }
        }
        // One pre-install stop, plus cleanup only if aa test was dispatched.
        CHECK_INTEGER(stops, running ? 2 : 1);
        CHECK(HasHdcCallContaining(calls, "aa test") == running);
        REQUIRE(calls.Count() > 0);
        CHECK(CallLine(calls, calls.Count() - 1).Contains(running ? "aa force-stop" : "rm -rf"));
    }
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
    fake.SetNodeRules(deviceBuildRules);
    fake.SetHdcRules(DeviceHdcRules(failingOutput.Data()).Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateTestRunTool(FakeLocalPortOwner), DeviceArguments(directory).Serialize().Data(),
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
