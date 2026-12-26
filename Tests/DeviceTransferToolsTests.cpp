#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/DeviceTransferTools.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const deviceListRule =
    "{\"match\":\"list targets\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\n\"}";

String MakeRulesWithList(const String& otherRuleText) {
    return String("[") + String(deviceListRule) + String(",") + otherRuleText + String("]");
}

String MakeRule(const char* match, const char* output) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), String(output));
    return rule.Serialize();
}

String LastCallLine(const FakeDeveco& fake) {
    const JsonValue calls = fake.HdcCalls();
    if (calls.Count() == 0) {
        return String();
    }
    return CallLine(calls, calls.Count() - 1);
}

void WriteFileContent(const String& path, const char* content) {
    uint32_t systemError = 0;
    CreateDirectories(ParentOf(path), systemError);
    WriteWholeFile(path, String(content), systemError);
}

}  // namespace

TEST_CASE(DevicePullDescribesExistingDirectoryContainer) {
    const ToolDescription description = CreateDeviceFileTool()->Describe();
    const JsonValue* properties = description.inputSchema.Find("properties");
    REQUIRE(properties != nullptr && properties->Find("localPath") != nullptr);
    const String text = properties->Find("localPath")->GetText("description");
    CHECK(text.Contains("container"));
    CHECK(text.Contains("basename"));
}

TEST_CASE(DevicePush) {
    FakeDeveco fake("DevicePush");
    REQUIRE(fake.IsReady());
    const String projectRoot = fake.Settings().projectRoots[0];
    uint32_t directoryError = 0;
    REQUIRE(CreateDirectories(projectRoot, directoryError));
    const String localFile = JoinPath(projectRoot, String("a.txt"));
    WriteFileContent(localFile, "payload");
    REQUIRE(FileExists(localFile));

    const String rules = MakeRulesWithList(
        MakeRule("file send", "FileTransfer finish, Size:7, File count = 1, time:29ms rate:0.24kB/s"));
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("action"), String("push"));
    arguments.SetText(String("localPath"), localFile);
    arguments.SetText(String("devicePath"), String("/data/local/tmp/a.txt"));
    const ToolResult result = CallTool(CreateDeviceFileTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("action")).Data(), "push");
    CHECK_TEXT(data.GetText(String("devicePath")).Data(), "/data/local/tmp/a.txt");
    CHECK(data.GetText(String("detail")).StartsWith(String("FileTransfer finish")));
    const String line = LastCallLine(fake);
    CHECK(line.StartsWith(String("-t 127.0.0.1:5555 file send ")));
    CHECK(line.EndsWith(String("/data/local/tmp/a.txt")));

    JsonValue missingArguments = JsonValue::NewObject();
    missingArguments.SetText(String("action"), String("push"));
    missingArguments.SetText(String("localPath"), JoinPath(projectRoot, String("missing.txt")));
    missingArguments.SetText(String("devicePath"), String("/data/local/tmp/missing.txt"));
    const ToolResult missingResult = CallTool(CreateDeviceFileTool(), missingArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(missingResult.IsError());
    CHECK(TextOf(missingResult).StartsWith(String("The local file does not exist: ")));

    JsonValue outsideArguments = JsonValue::NewObject();
    outsideArguments.SetText(String("action"), String("push"));
    outsideArguments.SetText(String("localPath"), String("C:\\Windows\\win.ini"));
    outsideArguments.SetText(String("devicePath"), String("/data/local/tmp/win.ini"));
    const ToolResult outsideResult = CallTool(CreateDeviceFileTool(), outsideArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(outsideResult.IsError());
    CHECK(TextOf(outsideResult).Contains(String("outside of the allowed project directories")));

    JsonValue relativeArguments = JsonValue::NewObject();
    relativeArguments.SetText(String("action"), String("push"));
    relativeArguments.SetText(String("localPath"), localFile);
    relativeArguments.SetText(String("devicePath"), String("data/x"));
    const ToolResult relativeResult = CallTool(CreateDeviceFileTool(), relativeArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(relativeResult.IsError());
    CHECK_TEXT(TextOf(relativeResult).Data(), "devicePath must be an absolute path on the device.");
}

TEST_CASE(DevicePull) {
    FakeDeveco fake("DevicePull");
    REQUIRE(fake.IsReady());
    const String projectRoot = fake.Settings().projectRoots[0];
    const String newDirectory = JoinPath(projectRoot, String("new"));
    const String targetFile = JoinPath(newDirectory, String("b.txt"));
    uint32_t removeError = 0;
    RemoveFile(targetFile, removeError);
    const String rules = MakeRulesWithList(R"json({"match":"file recv","output":"FileTransfer finish","receiveContent":"data"})json");
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("action"), String("pull"));
    arguments.SetText(String("localPath"), targetFile);
    arguments.SetText(String("devicePath"), String("/data/local/tmp/b.txt"));
    const ToolResult result = CallTool(CreateDeviceFileTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    CHECK(DirectoryExists(newDirectory));

    const String existingFile = JoinPath(projectRoot, String("existing.txt"));
    WriteFileContent(existingFile, "old");
    REQUIRE(FileExists(existingFile));
    JsonValue existingArguments = JsonValue::NewObject();
    existingArguments.SetText(String("action"), String("pull"));
    existingArguments.SetText(String("localPath"), existingFile);
    existingArguments.SetText(String("devicePath"), String("/data/local/tmp/c.txt"));
    const ToolResult existingResult = CallTool(CreateDeviceFileTool(), existingArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(existingResult.IsError());
    CHECK(TextOf(existingResult).StartsWith(String("The local path exists already")));

    JsonValue overwriteArguments = JsonValue::NewObject();
    overwriteArguments.SetText(String("action"), String("pull"));
    overwriteArguments.SetText(String("localPath"), existingFile);
    overwriteArguments.SetText(String("devicePath"), String("/data/local/tmp/c.txt"));
    overwriteArguments.SetBoolean(String("overwrite"), true);
    const ToolResult overwriteResult = CallTool(CreateDeviceFileTool(), overwriteArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!overwriteResult.IsError());
    String bytes;
    REQUIRE(ReadWholeFile(existingFile, 64, bytes, removeError));
    CHECK_TEXT(bytes.Data(), "data");
    fake.SetHdcRules(MakeRulesWithList(R"json({"match":"file recv","output":"failed","receiveContent":"partial"})json").Data());
    CHECK(CallTool(CreateDeviceFileTool(), overwriteArguments.Serialize().Data(), &fake.Settings(), nullptr).IsError());
    REQUIRE(ReadWholeFile(existingFile, 64, bytes, removeError));
    CHECK_TEXT(bytes.Data(), "data");

    JsonValue parentArguments = JsonValue::NewObject();
    parentArguments.SetText(String("action"), String("pull"));
    parentArguments.SetText(String("localPath"), projectRoot);
    parentArguments.SetText(String("devicePath"), String("/data/.."));
    parentArguments.SetBoolean(String("overwrite"), true);
    const ToolResult parentResult = CallTool(CreateDeviceFileTool(), parentArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(parentResult.IsError());
    CHECK_TEXT(TextOf(parentResult).Data(), "devicePath must name a file or a directory.");
}

TEST_CASE(DevicePullDirectoryPreservesExistingTree) {
    FakeDeveco fake("DevicePullDirectory");
    REQUIRE(fake.IsReady());
    const String parent = fake.Settings().projectRoots[0];
    uint32_t error = 0;
    REQUIRE(CreateDirectories(parent, error));
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText("action", "pull");
    arguments.SetText("localPath", parent);
    arguments.SetText("devicePath", "/data/local/tmp/tree");
    arguments.SetBoolean("overwrite", true);
    const String request = arguments.Serialize();
    fake.SetHdcRules(MakeRulesWithList(R"({"match":"file recv","output":"[Fail]partial","receiveDirectory":true,"receiveContent":"partial"})").Data());
    CHECK(CallTool(CreateDeviceFileTool(), request.Data(), &fake.Settings(), nullptr).IsError());
    Array<DirectoryEntry> entries;
    REQUIRE(ListDirectory(parent, entries, error));
    CHECK(entries.IsEmpty());

    fake.SetHdcRules(MakeRulesWithList(R"({"match":"file recv","output":"FileTransfer finish","receiveDirectory":true,"receiveContent":"original"})").Data());
    REQUIRE(!CallTool(CreateDeviceFileTool(), request.Data(), &fake.Settings(), nullptr).IsError());
    REQUIRE(ListDirectory(parent, entries, error));
    REQUIRE(entries.Count() == 1);
    CHECK(entries[0].name == "tree" && entries[0].isDirectory);
    const ToolResult conflict = CallTool(CreateDeviceFileTool(), request.Data(), &fake.Settings(), nullptr);
    CHECK(conflict.IsError());
    CHECK(TextOf(conflict).Contains("existing directory cannot be replaced"));
    CHECK(!LastCallLine(fake).Contains("file recv"));
    String original;
    REQUIRE(ReadWholeFile(JoinPath(parent, "tree\\nested\\data.txt"), 64, original, error));
    CHECK_TEXT(original.Data(), "original");
}

TEST_CASE(DevicePullNeverStagesBesideMissingAllowedRoot) {
    FakeDeveco fake("DevicePullMissingRoot");
    REQUIRE(fake.IsReady());
    const String parent = JoinPath(fake.ScratchDirectory(), "unapproved-parent");
    const String root = JoinPath(parent, "missing-root");
    fake.Settings().projectRoots[0] = root;
    REQUIRE(!DirectoryExists(parent));
    fake.SetHdcRules(MakeRulesWithList(R"({"match":"file recv","output":"FileTransfer finish","receiveContent":"data"})").Data());
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText("action", "pull");
    arguments.SetText("localPath", root);
    arguments.SetText("devicePath", "/data/local/tmp/file.txt");
    const ToolResult denied = CallTool(CreateDeviceFileTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(denied.IsError());
    CHECK(TextOf(denied).Contains("outside of the allowed project directories"));
    CHECK(!DirectoryExists(parent));
    CHECK(!LastCallLine(fake).Contains("file recv"));
}

TEST_CASE(DevicePullFails) {
    FakeDeveco fake("DevicePullFails");
    REQUIRE(fake.IsReady());
    const String projectRoot = fake.Settings().projectRoots[0];
    const String targetFile = JoinPath(projectRoot, String("missing.txt"));
    uint32_t removeError = 0;
    RemoveFile(targetFile, removeError);
    const String rules = MakeRulesWithList(MakeRule("file recv", "[Fail]Error opening file: no such file or directory, path:/x"));
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("action"), String("pull"));
    arguments.SetText(String("localPath"), targetFile);
    arguments.SetText(String("devicePath"), String("/x"));
    const ToolResult result = CallTool(CreateDeviceFileTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("hdc: Error opening file")));
}

TEST_CASE(DeviceForwardDeclaresExposureAndRemovalRisk) {
    const ToolDescription description = CreateDeviceForwardTool()->Describe();
    CHECK(description.destructive);
    CHECK(description.openWorld);
    CHECK(!description.readOnly);
    CHECK(description.description.Contains("expose"));
    CHECK(description.description.Contains("interrupt"));
}

TEST_CASE(DeviceForwardList) {
    FakeDeveco fake("DeviceForwardList");
    REQUIRE(fake.IsReady());
    const char* const listOutput =
        "127.0.0.1:5555    tcp:18081 tcp:18082    [Reverse]\n"
        "127.0.0.1:5555    tcp:18080 tcp:8080    [Forward]\n"
        "other    tcp:1 tcp:2    [Forward]\n";
    const String rules = MakeRulesWithList(MakeRule("fport ls", listOutput));
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("action"), String("list"));
    const ToolResult result = CallTool(CreateDeviceForwardTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("device")).Data(), "127.0.0.1:5555");
    const JsonValue* listedRules = data.Find(String("rules"));
    REQUIRE(listedRules != nullptr);
    REQUIRE(listedRules->Count() == 2);
    CHECK_TEXT(listedRules->ItemAt(0).Serialize().Data(), "{\"direction\":\"reverse\",\"from\":\"tcp:18081\",\"to\":\"tcp:18082\"}");
    CHECK_TEXT(listedRules->ItemAt(1).Serialize().Data(), "{\"direction\":\"forward\",\"from\":\"tcp:18080\",\"to\":\"tcp:8080\"}");

    const String emptyRules = MakeRulesWithList(MakeRule("fport ls", "[Empty]\n"));
    fake.SetHdcRules(emptyRules.Data());
    const ToolResult emptyResult = CallTool(CreateDeviceForwardTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!emptyResult.IsError());
    const JsonValue emptyData = DataOf(emptyResult);
    const JsonValue* emptyList = emptyData.Find(String("rules"));
    REQUIRE(emptyList != nullptr);
    CHECK_INTEGER(emptyList->Count(), 0);
}

TEST_CASE(DeviceForwardRespectsDeviceLockExceptForList) {
    FakeDeveco fake("DeviceForwardLock");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeRulesWithList(MakeRule("fport ls", "[Empty]\n")).Data());
    SystemLock held(DeviceLockName("127.0.0.1:5555"));
    REQUIRE(held.Lock(0, nullptr) == LockOutcome::Locked);
    JobManager jobs;
    // Run calls on a worker because a Windows mutex can be acquired recursively on its own thread.
    const char* const changes[] = {
        R"({"action":"add","direction":"reverse","hostPort":18080,"devicePort":8080})",
        R"({"action":"remove","hostPort":18080,"devicePort":8080})"
    };
    for (const char* change : changes) {
        const ToolResult answer = CallTool(WithBackgroundWait(CreateDeviceForwardTool), change, &fake.Settings(), &jobs);
        CHECK(answer.IsError());
        CHECK(TextOf(answer).Contains("Cannot reserve the device"));
        CHECK(LastCallLine(fake).Contains("list targets"));
    }
    CHECK_INTEGER(fake.HdcCalls().Count(), 2);
    const ToolResult list = CallTool(WithBackgroundWait(CreateDeviceForwardTool), R"({"action":"list"})", &fake.Settings(), &jobs);
    CHECK(!list.IsError());
    CHECK(LastCallLine(fake).Contains("fport ls"));
}

TEST_CASE(DeviceForwardAdd) {
    FakeDeveco fake("DeviceForwardAdd");
    REQUIRE(fake.IsReady());
    const String rules = MakeRulesWithList(
        MakeRule("fport tcp:18080 tcp:8080", "Forwardport result:OK") + String(",") +
        MakeRule("rport tcp:18081 tcp:18082", "Forwardport result:OK"));
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("action"), String("add"));
    arguments.SetInteger(String("hostPort"), 18080);
    arguments.SetInteger(String("devicePort"), 8080);
    const ToolResult result = CallTool(CreateDeviceForwardTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean(String("active"), false));
    CHECK_TEXT(data.GetText(String("from")).Data(), "tcp:18080");
    CHECK_TEXT(data.GetText(String("to")).Data(), "tcp:8080");

    JsonValue reverseArguments = JsonValue::NewObject();
    reverseArguments.SetText(String("action"), String("add"));
    reverseArguments.SetText(String("direction"), String("reverse"));
    reverseArguments.SetInteger(String("hostPort"), 18082);
    reverseArguments.SetInteger(String("devicePort"), 18081);
    const ToolResult reverseResult = CallTool(CreateDeviceForwardTool(), reverseArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!reverseResult.IsError());
    CHECK_TEXT(DataOf(reverseResult).GetText(String("from")).Data(), "tcp:18081");

    JsonValue missingArguments = JsonValue::NewObject();
    missingArguments.SetText(String("action"), String("add"));
    const ToolResult missingResult = CallTool(CreateDeviceForwardTool(), missingArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(missingResult.IsError());
    CHECK_TEXT(TextOf(missingResult).Data(), "hostPort and devicePort are required for the action add.");
}

TEST_CASE(DeviceForwardRemove) {
    FakeDeveco fake("DeviceForwardRemove");
    REQUIRE(fake.IsReady());
    const String rules = MakeRulesWithList(MakeRule("fport rm tcp:18080 tcp:8080", "Remove forward ruler success, ruler:tcp:18080 tcp:8080"));
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("action"), String("remove"));
    arguments.SetInteger(String("hostPort"), 18080);
    arguments.SetInteger(String("devicePort"), 8080);
    const ToolResult result = CallTool(CreateDeviceForwardTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    CHECK(!DataOf(result).GetBoolean(String("active"), true));

    const String failingRules = MakeRulesWithList(
        MakeRule("fport rm tcp:18090 tcp:8090", "[Fail]Remove forward ruler failed, ruler is not exist tcp:18090 tcp:8090"));
    fake.SetHdcRules(failingRules.Data());
    JsonValue failingArguments = JsonValue::NewObject();
    failingArguments.SetText(String("action"), String("remove"));
    failingArguments.SetInteger(String("hostPort"), 18090);
    failingArguments.SetInteger(String("devicePort"), 8090);
    const ToolResult failingResult = CallTool(CreateDeviceForwardTool(), failingArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(failingResult.IsError());
    CHECK(TextOf(failingResult).StartsWith(String("hdc: Remove forward ruler failed")));
}

TEST_CASE(DeviceShellOff) {
    FakeDeveco fake("DeviceShellOff");
    REQUIRE(fake.IsReady());
    CHECK(!fake.Settings().allowDeviceShell);
    const String rules = String("[") + String(deviceListRule) + String("]");
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("command"), String("echo hi"));
    const ToolResult result = CallTool(CreateDeviceShellTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("device_shell is turned off.")));
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
}

TEST_CASE(DeviceShellSeparatesFailTextFromTransportFailure) {
    FakeDeveco fake("DeviceShellFailText");
    REQUIRE(fake.IsReady());
    fake.Settings().allowDeviceShell = true;
    const char* const request = R"({"command":"echo '[Fail] example'"})";
    fake.SetHdcRules(MakeRulesWithList(R"({"match":"shell","output":"[Fail] example\n","shellExitCode":0})").Data());
    const ToolResult echoed = CallTool(CreateDeviceShellTool(), request, &fake.Settings(), nullptr);
    REQUIRE(!echoed.IsError());
    CHECK_TEXT(DataOf(echoed).GetText("output").Data(), "[Fail] example\n");
    CHECK_INTEGER(DataOf(echoed).GetInteger("exitCode", -1), 0);
    fake.SetHdcRules(MakeRulesWithList(R"({"match":"shell","output":"[Fail] transport failed"})").Data());
    const ToolResult absent = CallTool(CreateDeviceShellTool(), request, &fake.Settings(), nullptr);
    CHECK(absent.IsError());
    CHECK(TextOf(absent).Contains("transport failed"));
    fake.SetHdcRules(MakeRulesWithList(R"({"match":"shell","output":"[Fail] example","errorOutput":"[Fail] disconnected","shellExitCode":0})").Data());
    const ToolResult disconnected = CallTool(CreateDeviceShellTool(), request, &fake.Settings(), nullptr);
    CHECK(disconnected.IsError());
    CHECK(TextOf(disconnected).Contains("disconnected"));
    CHECK(!TextOf(disconnected).Contains("harmonyMcpExit-"));
    fake.SetHdcRules(MakeRulesWithList(R"({"match":"shell","output":"[Fail] example","exitCode":2,"shellExitCode":0})").Data());
    CHECK(CallTool(CreateDeviceShellTool(), request, &fake.Settings(), nullptr).IsError());
}

TEST_CASE(DeviceShellRuns) {
    FakeDeveco fake("DeviceShellRuns");
    REQUIRE(fake.IsReady());
    fake.Settings().allowDeviceShell = true;
    const String rules = MakeRulesWithList(R"({"match":"shell","output":"one\ntwo\n","shellExitCode":3})");
    fake.SetHdcRules(rules.Data());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("command"), String("echo one; echo two"));
    const ToolResult result = CallTool(CreateDeviceShellTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger(String("exitCode"), -1), 3);
    CHECK_TEXT(data.GetText(String("output")).Data(), "one\ntwo\n");

    fake.SetHdcRules(MakeRulesWithList(R"({"match":"shell","output":"harmonyMcpExit=9\r\nlast","shellExitCode":0})").Data());
    arguments.SetText("command", "printf 'harmonyMcpExit=9\\r\\nlast'");
    const ToolResult noNewline = CallTool(CreateDeviceShellTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    REQUIRE(!noNewline.IsError());
    CHECK_INTEGER(DataOf(noNewline).GetInteger("exitCode", -1), 0);
    CHECK_TEXT(DataOf(noNewline).GetText("output").Data(), "harmonyMcpExit=9\r\nlast");

    fake.SetHdcRules(MakeRulesWithList(R"({"match":"shell","shellExitCode":1})").Data());
    arguments.SetText("command", "false");
    const ToolResult empty = CallTool(CreateDeviceShellTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    REQUIRE(!empty.IsError());
    CHECK_INTEGER(DataOf(empty).GetInteger("exitCode", -1), 1);
    CHECK(DataOf(empty).GetText("output").IsEmpty());

    const String plainRules = MakeRulesWithList(MakeRule("shell", "only\n"));
    fake.SetHdcRules(plainRules.Data());
    const ToolResult plainResult = CallTool(CreateDeviceShellTool(), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!plainResult.IsError());
    const JsonValue plainData = DataOf(plainResult);
    CHECK(plainData.Find(String("exitCode")) == nullptr);
    CHECK_TEXT(plainData.GetText(String("output")).Data(), "only\n");
}

}  // namespace HarmonyMcp
