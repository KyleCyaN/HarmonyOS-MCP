#include "TestFramework.h"

#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Core/WideString.h"
#include "FakeDeveco.h"
#include "FakePortOwner.h"
#include "Mcp/Tool.h"
#include "ToolTestSupport.h"
#include "Tools/AppRunTool.h"
#include "Tools/JobStatusTool.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr const char* const capturedImageBase64 =
    "iVBORw0KGgoAAAANSUhEUgAAACgAAAAUCAIAAABwJOjsAAAAJ0lEQVR42mP4z8BANqJA63+GUYtHLR61eNTiUYtHLR61eNTikWMxAGDtHQ7V1k7XAAAAAElFTkSuQmCC";

void AddRule(JsonValue& rules, const char* match, const String& output, int64_t uses = 0) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), output);
    if (uses > 0) {
        rule.SetInteger(String("uses"), uses);
    }
    rules.Push(Move(rule));
}

// Rules in the documented order: device list, ls, pidof, install, send, start, log, dump, picture.
JsonValue HdcRules(const String& bundleName) {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    AddRule(rules, "ls -t", String());
    AddRule(rules, "pidof", String("77"));
    AddRule(rules, "bm install", String("install bundle successfully."));
    AddRule(rules, "file send", String("FileTransfer finish"));
    AddRule(rules, "aa start", String("start ability successfully."));
    AddRule(rules, "hilog", String("2026-12-25 05:14:15\n2026-12-25 05:14:17.983 77 77 E A01234/Demo: bad\n"));
    AddRule(rules, "hidumper",
            String("demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nTotal window num: 1\nharmonyMcpProcesses\n77 ") + bundleName + String("\n"));
    AddRule(rules, "snapshot_display", String("success\nharmonyMcpFile\n") + String(capturedImageBase64));
    AddRule(rules, "", String());
    return rules;
}

void WriteHap(const String& directory) {
    uint32_t systemError = 0;
    const String path = JoinPath(directory, String("entry\\build\\default\\outputs\\default\\entry-default-unsigned.hap"));
    (void)CreateDirectories(ParentOf(path), systemError);
    (void)WriteWholeFile(path, String("data"), systemError);
}

String BundleNameOf(const String& directory) {
    ProjectModel project;
    String problem;
    if (!LoadProject(directory, project, problem)) {
        return String();
    }
    return project.bundleName;
}

JsonValue RunArguments(const String& directory, bool screenshot) {
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), directory);
    arguments.SetText(String("ability"), String("EntryAbility"));
    arguments.SetBoolean(String("skipBuild"), true);
    arguments.SetBoolean(String("screenshot"), screenshot);
    return arguments;
}

bool HasContentItemOfType(const ToolResult& result, const char* typeName) {
    const JsonValue content = result.Content();
    for (size_t i = 0; i < content.Count(); ++i) {
        if (content.ItemAt(i).GetText(String("type")) == String(typeName)) {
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

TEST_CASE(AppRunRejectsInvalidBundleBeforeDeviceSelection) {
    CHECK(!CreateAppRunTool(FakeLocalPortOwner)->Describe().idempotent);
    FakeDeveco fake("AppRunInvalidBundle");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "InvalidBundle");
    REQUIRE(!directory.IsEmpty());
    uint32_t error = 0;
    REQUIRE(WriteWholeFile(JoinPath(directory, "AppScope/app.json5"), R"({"app":{"bundleName":"bad name"}})", error));
    JobManager jobs;
    JsonValue arguments = RunArguments(directory, false);
    for (int skip = 0; skip < 2; ++skip) {
        arguments.SetBoolean("skipBuild", skip != 0);
        const ToolResult reply = CallTool(CreateAppRunTool(FakeLocalPortOwner), arguments.Serialize().Data(), &fake.Settings(), &jobs);
        REQUIRE(reply.IsError());
        CHECK(TextOf(reply).Contains("bundle name"));
    }
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
}

TEST_CASE(AppRunUsesProductBundleAndReportsPostLaunchCrashQueryFailure) {
    FakeDeveco fake("AppRunProduct");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    uint32_t error = 0;
    const String profile = R"({
        "app":{"products":[{"name":"qa","bundleName":"com.example.qa"}]},
        "modules":[{"name":"entry","srcPath":"entry","targets":[{"name":"default","applyToProducts":["qa"]}]}]
    })";
    REQUIRE(WriteWholeFile(JoinPath(directory, "build-profile.json5"), profile, error));
    const String hap = JoinPath(directory, "entry/build/qa/outputs/default/entry-default-unsigned.hap");
    REQUIRE(CreateDirectories(ParentOf(hap), error));
    REQUIRE(WriteWholeFile(hap, "qa", error));
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "ls -t", "", 1);
    AddRule(rules, "ls -t", "Permission denied");
    const JsonValue defaults = HdcRules("com.example.qa");
    for (size_t i = 0; i < defaults.Count(); ++i) {
        rules.Push(defaults.ItemAt(i));
    }
    fake.SetHdcRules(rules.Serialize().Data());
    JobManager jobs;
    JsonValue args = RunArguments(directory, false);
    args.SetText("product", "qa");
    const ToolResult reply = CallTool(CreateAppRunTool(FakeLocalPortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    REQUIRE(!reply.IsError());
    const JsonValue data = DataOf(reply);
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    CHECK_TEXT(result->GetText("app").Data(), "com.example.qa");
    CHECK(result->GetText("crashCheckProblem").Contains("Permission denied"));
    const JsonValue calls = fake.HdcCalls();
    CHECK(HasHdcCallContaining(calls, "force-stop 'com.example.qa'"));
    CHECK(HasHdcCallContaining(calls, "-b 'com.example.qa'"));
    CHECK(!HasHdcCallContaining(calls, "com.example.sample"));
}

TEST_CASE(AppRunRefusesReusedLocalPortAfterBuild) {
    FakeDeveco fake("AppRunPortChanged");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    uint32_t error = 0;
    REQUIRE(CreateDirectories(JoinPath(directory, "oh_modules"), error));
    fake.SetNodeRules(R"([{"match":"assembleHap","output":"> hvigor UP-TO-DATE :entry:default@PackageHap...\n> hvigor BUILD SUCCESSFUL in 1 s"}])");
    fake.SetHdcRules(HdcRules(BundleNameOf(directory)).Serialize().Data());
    static volatile long observations = 0;
    InterlockedExchange(&observations, 0);
    const auto replaced = [](uint16_t port) {
        PortOwner owner = FakeLocalPortOwner(port);
        if (InterlockedIncrement(&observations) > 1) {
            ++owner.created;
        }
        return owner;
    };
    JobManager jobs;
    JsonValue args = RunArguments(directory, false);
    args.SetBoolean("skipBuild", false);
    const ToolResult reply = CallTool(CreateAppRunTool(replaced), args.Serialize().Data(), &fake.Settings(), &jobs);
    REQUIRE(reply.IsError());
    CHECK(TextOf(reply).Contains("listener changed"));
    CHECK_INTEGER(fake.NodeCalls().Count(), 1);
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "force-stop"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "file send"));
}

TEST_CASE(AppRunRejectsLinkedPackageBeforeStop) {
    FakeDeveco fake("AppRunLinkedPackage");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Linked");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    const String hap = JoinPath(directory, "entry/build/default/outputs/default/entry-default-unsigned.hap");
    const String other = JoinPath(fake.Settings().projectRoots[0], "other.hap");
    REQUIRE(CreateHardLinkW(WideString(other).Data(), WideString(hap).Data(), nullptr));
    fake.SetHdcRules(HdcRules(BundleNameOf(directory)).Serialize().Data());
    JobManager jobs;
    const ToolResult reply = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    REQUIRE(reply.IsError());
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "force-stop"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "file send"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "bm install"));
}

TEST_CASE(AppRunRechecksPackageAfterStop) {
    FakeDeveco fake("AppRunChangedPackage");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Changed");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", JoinPath(directory, "entry/build/default/outputs/default/entry-default-unsigned.hap"));
    write.SetText("content", "changed during stop");
    JsonValue stop = JsonValue::NewObject();
    stop.SetText("match", "force-stop");
    stop.SetText("output", "force stop process successfully.");
    stop.Set("writeFile", Move(write));
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", "127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n");
    rules.Push(Move(stop));
    fake.SetHdcRules(rules.Serialize().Data());
    JobManager jobs;
    const ToolResult reply = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    REQUIRE(reply.IsError());
    CHECK(TextOf(reply).Contains("changed"));
    CHECK(HasHdcCallContaining(fake.HdcCalls(), "force-stop"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "file send"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "bm install"));
}

TEST_CASE(AppRunRejectsFeatureWithoutEntryBeforeStop) {
    FakeDeveco fake("AppRunMissingEntry");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "MissingEntry");
    REQUIRE(!directory.IsEmpty());
    const char* profile = R"json({
        "app":{"products":[{"name":"default"}]},
        "modules":[{"name":"entry","srcPath":"./entry"},{"name":"feature","srcPath":"./feature"}]
    })json";
    uint32_t error = 0;
    REQUIRE(WriteWholeFile(JoinPath(directory, "build-profile.json5"), profile, error));
    REQUIRE(CreateDirectories(JoinPath(directory, "feature/src/main"), error));
    REQUIRE(WriteWholeFile(JoinPath(directory, "feature/src/main/module.json5"), R"({"module":{"type":"feature"}})", error));
    REQUIRE(CreateDirectories(JoinPath(directory, "oh_modules"), error));
    const String feature = JoinPath(directory, "feature/build/default/outputs/default/feature-unsigned.hap");
    REQUIRE(CreateDirectories(ParentOf(feature), error));
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", feature);
    write.SetText("content", "new feature");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "assembleHap");
    rule.SetText("output", "> hvigor BUILD SUCCESSFUL in 1 s");
    rule.Set("writeFile", Move(write));
    JsonValue rules = JsonValue::NewArray();
    rules.Push(Move(rule));
    fake.SetNodeRules(rules.Serialize().Data());
    fake.SetHdcRules(HdcRules(BundleNameOf(directory)).Serialize().Data());
    JobManager jobs;
    JsonValue arguments = RunArguments(directory, false);
    for (int skip = 0; skip < 2; ++skip) {
        arguments.SetBoolean("skipBuild", skip != 0);
        const ToolResult reply = CallTool(CreateAppRunTool(FakeLocalPortOwner), arguments.Serialize().Data(), &fake.Settings(), &jobs);
        REQUIRE(reply.IsError());
        CHECK(TextOf(reply).Contains("required module entry"));
        CHECK(FileExists(feature));
    }
    CHECK_INTEGER(fake.NodeCalls().Count(), 1);
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "force-stop"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "file send"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "bm install"));
}

TEST_CASE(AppRunWorks) {
    FakeDeveco fake("AppRunWorks");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunApp");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    {
        uint32_t testError = 0;
        const String testPath =
            JoinPath(directory, String("entry\\build\\default\\outputs\\ohosTest\\entry-ohosTest-unsigned.hap"));
        (void)CreateDirectories(ParentOf(testPath), testError);
        (void)WriteWholeFile(testPath, String("test"), testError);
    }
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, true).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("state")).Data(), "succeeded");
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK(jobResult->GetBoolean(String("running")));
    CHECK_TEXT(jobResult->GetText(String("ability")).Data(), "EntryAbility");
    const JsonValue* errorLines = jobResult->Find(String("errorLines"));
    REQUIRE(errorLines != nullptr);
    CHECK_INTEGER(errorLines->Count(), 1);
    CHECK(HasContentItemOfType(result, "image"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "ohosTest"));
}

TEST_CASE(AppRunDeferredPicture) {
    FakeDeveco fake("AppRunDeferredPicture");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Deferred");
    WriteHap(directory);
    fake.SetHdcRules(HdcRules(BundleNameOf(directory)).Serialize().Data());
    JobManager jobs;
    JsonValue args = RunArguments(directory, true);
    args.SetInteger("waitSeconds", 0);
    const ToolResult started = CallTool(CreateAppRunTool(FakeLocalPortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    const String id = DataOf(started).GetText("jobId");
    REQUIRE(!id.IsEmpty());
    JsonValue query = JsonValue::NewObject();
    query.SetText("jobId", id);
    query.SetInteger("waitSeconds", 15);
    const ToolResult fetched = CallTool(CreateJobStatusTool(), query.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(HasContentItemOfType(fetched, "image"));
    CHECK(jobs.List()[0].jpeg.IsEmpty());
}

TEST_CASE(AppRunNoPicture) {
    FakeDeveco fake("AppRunNoPicture");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunApp");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "snapshot_display"));
}

TEST_CASE(AppRunDoesNotAttributeOldCrashWithoutBaseline) {
    FakeDeveco fake("AppRunCrashBaselineUnavailable");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunApp");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());

    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "ls -t", "Permission denied", 1);
    AddRule(rules, "ls -t", String("jscrash-") + bundleName + "-100-20261225051133275.log");
    const JsonValue defaults = HdcRules(bundleName);
    for (size_t i = 0; i < defaults.Count(); ++i) {
        rules.Push(defaults.ItemAt(i));
    }
    fake.SetHdcRules(rules.Serialize().Data());
    JobManager jobs;
    const ToolResult reply = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    REQUIRE(!reply.IsError());
    const JsonValue data = DataOf(reply);
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    CHECK(result->GetBoolean("running"));
    CHECK(result->Find("crash") == nullptr);
    CHECK(result->GetText("crashCheckProblem").Contains("Permission denied"));
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "head -c"));
}

TEST_CASE(AppRunCrash) {
    FakeDeveco fake("AppRunCrash");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunApp");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());

    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    // The first listing before the start is empty; the one after it shows a new crash.
    AddRule(rules, "ls -t", String(), 1);
    AddRule(rules, "ls -t", String("jscrash-") + bundleName + String("-100-20261225051133275.log"));
    AddRule(rules, "pidof", String());
    AddRule(rules, "head -c", String("Reason:Error\nError name:TypeError\nError message:planned\nStacktrace:\nat x\n"));
    AddRule(rules, "bm install", String("install bundle successfully."));
    AddRule(rules, "file send", String("FileTransfer finish"));
    AddRule(rules, "aa start", String("start ability successfully."));
    AddRule(rules, "hilog", String("2026-12-25 05:14:15\n"));
    AddRule(rules, "hidumper", String("harmonyMcpProcesses\n"));
    AddRule(rules, "snapshot_display", String("success\nharmonyMcpFile\n"));
    AddRule(rules, "", String());
    fake.SetHdcRules(rules.Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->GetText(String("problem")).Data(), "The app crashed after its start.");
    const JsonValue* crash = jobResult->Find(String("crash"));
    REQUIRE(crash != nullptr);
    CHECK_TEXT(crash->GetText(String("message")).Data(), "TypeError: planned");
}

TEST_CASE(AppRunInstallFails) {
    FakeDeveco fake("AppRunInstallFails");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunApp");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());

    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    AddRule(rules, "ls -t", String());
    AddRule(rules, "pidof", String("77"));
    AddRule(rules, "bm install", String("error: failed to install bundle.\ncode:9568337\nerror: install parse unexpected."));
    AddRule(rules, "file send", String("FileTransfer finish"));
    AddRule(rules, "aa start", String("start ability successfully."));
    AddRule(rules, "hilog", String("2026-12-25 05:14:15\n"));
    AddRule(rules, "hidumper", String("harmonyMcpProcesses\n"));
    AddRule(rules, "snapshot_display", String("success\nharmonyMcpFile\n"));
    AddRule(rules, "", String());
    fake.SetHdcRules(rules.Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->GetText(String("step")).Data(), "install");
}

TEST_CASE(AppRunNoPackage) {
    FakeDeveco fake("AppRunNoPackage");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunAppNoPackage");
    REQUIRE(!directory.IsEmpty());
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());

    JobManager jobs;
    const ToolResult result = CallTool(CreateAppRunTool(FakeLocalPortOwner), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK(jobResult->GetText(String("problem")).StartsWith(String("No HAP file was found.")));
}

TEST_CASE(AppRunBuildFails) {
    FakeDeveco fake("AppRunBuildFails");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunApp");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());
    fake.SetNodeRules("[{\"match\":\"\",\"errorOutput\":\"ERROR: broken\",\"exitCode\":1}]");

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), directory);
    arguments.SetText(String("ability"), String("EntryAbility"));
    arguments.SetBoolean(String("screenshot"), false);

    JobManager jobs;
    const ToolResult result = CallTool(CreateAppRunTool(FakeLocalPortOwner), arguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->GetText(String("step")).Data(), "build");
}

TEST_CASE(AppRunUnknownProduct) {
    FakeDeveco fake("AppRunUnknownProduct");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "RunApp");
    REQUIRE(!directory.IsEmpty());
    WriteHap(directory);
    const String bundleName = BundleNameOf(directory);
    REQUIRE(!bundleName.IsEmpty());
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());

    JsonValue arguments = RunArguments(directory, false);
    arguments.SetText(String("product"), String("x"));

    JobManager jobs;
    const ToolResult result = CallTool(CreateAppRunTool(FakeLocalPortOwner), arguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The project has no product named x.");
}

}  // namespace HarmonyMcp
