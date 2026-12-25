#include "TestFramework.h"

#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "FakeDeveco.h"
#include "Mcp/Tool.h"
#include "ToolTestSupport.h"
#include "Tools/AppRunTool.h"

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
            String("demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nharmonyMcpProcesses\n77 ") + bundleName + String("\n"));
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
    const ToolResult result = CallTool(CreateAppRunTool(), RunArguments(directory, true).Serialize().Data(), &fake.Settings(), &jobs);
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
    const ToolResult result = CallTool(CreateAppRunTool(), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    CHECK(!HasHdcCallContaining(fake.HdcCalls(), "snapshot_display"));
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
    const ToolResult result = CallTool(CreateAppRunTool(), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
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
    const ToolResult result = CallTool(CreateAppRunTool(), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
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
    const ToolResult result = CallTool(CreateAppRunTool(), RunArguments(directory, false).Serialize().Data(), &fake.Settings(), &jobs);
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
    const ToolResult result = CallTool(CreateAppRunTool(), arguments.Serialize().Data(), &fake.Settings(), &jobs);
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
    const ToolResult result = CallTool(CreateAppRunTool(), arguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The project has no product named x.");
}

}  // namespace HarmonyMcp
