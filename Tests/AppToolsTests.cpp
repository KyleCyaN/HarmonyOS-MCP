#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "FakeDeveco.h"
#include "FakePortOwner.h"
#include "ToolTestSupport.h"
#include "Tools/AppTools.h"

namespace HarmonyMcp {

namespace {

// Rule texts carry JSON: a line end is \\n and a tab is \\t so the JSON sees \n and \t.
const char* const deviceListRule =
    "{\"match\":\"list targets\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\n\"}";

String RulesText(const String& otherRules) {
    if (otherRules.IsEmpty()) {
        return String("[") + String(deviceListRule) + String("]");
    }
    return String("[") + String(deviceListRule) + String(",") + otherRules + String("]");
}

String WriteProjectFile(FakeDeveco& fake, const char* name, const char* content) {
    const String projectRoot = fake.Settings().projectRoots[0];
    uint32_t directoryError = 0;
    CreateDirectories(projectRoot, directoryError);
    const String path = JoinPath(projectRoot, String(name));
    uint32_t fileError = 0;
    WriteWholeFile(path, String(content), fileError);
    return path;
}

JsonValue PackagesArguments(const String& path) {
    JsonValue packages = JsonValue::NewArray();
    packages.Push(JsonValue::FromText(path));
    JsonValue arguments = JsonValue::NewObject();
    arguments.Set(String("packages"), Move(packages));
    return arguments;
}

String DumpListRuleText() {
    return String("{\"match\":\"bm dump -a\",\"output\":\"ID: 100:\\n\\tcom.example.demo\\n\\tcom.huawei.adminauth\\n\"}");
}

String DumpDetailsRuleText() {
    return String("{\"match\":\"bm dump -n\",\"output\":\"com.example.demo:\\n"
        "{\\\"name\\\":\\\"com.example.demo\\\",\\\"versionName\\\":\\\"1.0.0\\\",\\\"versionCode\\\":5,"
        "\\\"entryModuleName\\\":\\\"entry\\\",\\\"reqPermissions\\\":[\\\"p\\\"],"
        "\\\"hapModuleInfos\\\":[{\\\"name\\\":\\\"entry\\\",\\\"mainAbility\\\":\\\"EntryAbility\\\","
        "\\\"abilityInfos\\\":[]}]}\"}");
}

}  // namespace

TEST_CASE(AppInstallValidPackage) {
    FakeDeveco fake("AppInstallValidPackage");
    REQUIRE(fake.IsReady());
    const String packagePath = WriteProjectFile(fake, "a.hap", "hap");
    REQUIRE(FileExists(packagePath));
    fake.SetHdcRules(RulesText(
        "{\"match\":\"file send\",\"output\":\"FileTransfer finish, Size:3, File count = 1, time:10ms rate:0.3kB/s\"},"
        "{\"match\":\"bm install\",\"output\":\"install bundle successfully.\"},"
        "{\"match\":\"\",\"output\":\"\"}").Data());
    const JsonValue arguments = PackagesArguments(packagePath);
    const ToolResult result = CallTool(CreateAppInstallTool(FakeLocalPortOwner), arguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean(String("installed"), false));
    CHECK(data.Find(String("device")) != nullptr);
}

TEST_CASE(AppInstallProtectsLaterPackageDuringFirstTransfer) {
    FakeDeveco fake("AppInstallPinned");
    REQUIRE(fake.IsReady());
    const String first = WriteProjectFile(fake, "first.hap", "main");
    const String second = WriteProjectFile(fake, "second.hsp", "shared");
    JsonValue args = PackagesArguments(first);
    args.FindMutable("packages")->Push(JsonValue::FromText(second));
    JsonValue defaults;
    JsonParseError parseError;
    REQUIRE(ParseJson(RulesText(
        R"({"match":"file send","output":"FileTransfer finish"},)"
        R"({"match":"bm install","output":"install bundle successfully."},{"match":"","output":""})"), defaults, parseError));
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", second);
    write.SetText("content", "replacement");
    JsonValue firstTransfer = JsonValue::NewObject();
    firstTransfer.SetText("match", "file send");
    firstTransfer.SetText("output", "FileTransfer finish");
    firstTransfer.SetInteger("uses", 1);
    firstTransfer.Set("writeFile", Move(write));
    JsonValue rules = JsonValue::NewArray();
    rules.Push(Move(firstTransfer));
    for (size_t i = 0; i < defaults.Count(); ++i) {
        rules.Push(defaults.ItemAt(i));
    }
    fake.SetHdcRules(rules.Serialize().Data());
    const ToolResult reply = CallTool(CreateAppInstallTool(FakeLocalPortOwner), args.Serialize().Data(), &fake.Settings(), nullptr);
    REQUIRE(!reply.IsError());
    String bytes;
    uint32_t error = 0;
    REQUIRE(ReadWholeFile(second, 64, bytes, error));
    CHECK_TEXT(bytes.Data(), "shared");
    CHECK(WriteWholeFile(second, "released", error));
}

TEST_CASE(AppInstallRejectsBadInput) {
    FakeDeveco fakeText("AppInstallRejectsText");
    REQUIRE(fakeText.IsReady());
    const String textPath = WriteProjectFile(fakeText, "a.txt", "text");
    REQUIRE(FileExists(textPath));
    fakeText.SetHdcRules(deviceListRule);
    const JsonValue textArguments = PackagesArguments(textPath);
    const ToolResult textResult = CallTool(CreateAppInstallTool(FakeLocalPortOwner), textArguments.Serialize().Data(), &fakeText.Settings(), nullptr);
    CHECK(textResult.IsError());
    CHECK(TextOf(textResult).StartsWith(String("Only .hap and .hsp files can be installed")));
    CHECK_INTEGER(fakeText.HdcCalls().Count(), 0u);

    FakeDeveco fakeMissing("AppInstallRejectsMissing");
    REQUIRE(fakeMissing.IsReady());
    const String missingPath = JoinPath(fakeMissing.Settings().projectRoots[0], String("missing.hap"));
    fakeMissing.SetHdcRules(deviceListRule);
    const JsonValue missingArguments = PackagesArguments(missingPath);
    const ToolResult missingResult = CallTool(CreateAppInstallTool(FakeLocalPortOwner), missingArguments.Serialize().Data(), &fakeMissing.Settings(), nullptr);
    CHECK(missingResult.IsError());
    CHECK(TextOf(missingResult).StartsWith(String("The file does not exist")));
    CHECK_INTEGER(fakeMissing.HdcCalls().Count(), 0u);

    FakeDeveco fakeOutside("AppInstallRejectsOutside");
    REQUIRE(fakeOutside.IsReady());
    fakeOutside.SetHdcRules(deviceListRule);
    const JsonValue outsideArguments = PackagesArguments(String("C:\\Windows\\win.ini"));
    const ToolResult outsideResult = CallTool(CreateAppInstallTool(FakeLocalPortOwner), outsideArguments.Serialize().Data(), &fakeOutside.Settings(), nullptr);
    CHECK(outsideResult.IsError());
    CHECK(TextOf(outsideResult).Contains(String("outside of the allowed project directories")));
    CHECK_INTEGER(fakeOutside.HdcCalls().Count(), 0u);
}

TEST_CASE(AppUninstallNeedsConfirm) {
    FakeDeveco fake("AppUninstallNeedsConfirm");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(
        "{\"match\":\"bm uninstall\",\"output\":\"uninstall bundle successfully.\"}").Data());
    const ToolResult missingResult = CallTool(CreateAppUninstallTool(FakeLocalPortOwner), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(missingResult.IsError());
    CHECK(TextOf(missingResult).StartsWith(String("schema: ")));

    const ToolResult falseResult = CallTool(
        CreateAppUninstallTool(FakeLocalPortOwner), "{\"app\":\"com.example.demo\",\"confirm\":false}", &fake.Settings(), nullptr);
    CHECK(falseResult.IsError());
    CHECK_TEXT(TextOf(falseResult).Data(), "Uninstalling com.example.demo needs confirm=true.");

    const ToolResult result = CallTool(
        CreateAppUninstallTool(FakeLocalPortOwner), "{\"app\":\"com.example.demo\",\"confirm\":true}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean(String("uninstalled"), false));
    CHECK_TEXT(data.GetText(String("app")).Data(), "com.example.demo");
}

TEST_CASE(AppRestartChecksMainAbilityBeforeStop) {
    FakeDeveco fake("AppRestartInvalidAbility");
    REQUIRE(fake.IsReady());
    const String rules = DumpDetailsRuleText().Replace("EntryAbility", "Invalid Name") +
        R"(,{"match":"force-stop","output":"force stop process successfully."})";
    fake.SetHdcRules(RulesText(rules).Data());
    const ToolResult result = CallTool(CreateAppLaunchTool(FakeLocalPortOwner),
        R"({"app":"com.example.demo","restart":true})", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("force-stop"));
    CHECK(!fake.HdcCalls().Serialize().Contains("aa start"));
    CHECK(CreateAppLaunchTool(FakeLocalPortOwner)->Describe().destructive);
    CHECK(CreateAppStopTool(FakeLocalPortOwner)->Describe().destructive);
}

TEST_CASE(AppLaunchRestarts) {
    FakeDeveco fake("AppLaunchRestarts");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(
        "{\"match\":\"pidof\",\"output\":\"77\\n\"},"
        "{\"match\":\"aa start\",\"output\":\"start ability successfully.\\n\"},"
        "{\"match\":\"force-stop\",\"output\":\"force stop process successfully.\\n\"}").Data());
    const ToolResult result = CallTool(
        CreateAppLaunchTool(FakeLocalPortOwner),
        "{\"app\":\"com.example.demo\",\"ability\":\"EntryAbility\",\"restart\":true,\"parameters\":{\"name\":\"x\",\"count\":3}}",
        &fake.Settings(),
        nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean(String("running"), false));
    const JsonValue calls = fake.HdcCalls();
    size_t forceStopIndex = calls.Count();
    size_t parameterIndex = calls.Count();
    for (size_t callIndex = 0; callIndex < calls.Count(); ++callIndex) {
        const String line = CallLine(calls, callIndex);
        if (forceStopIndex == calls.Count() && line.Contains(String("force-stop"))) {
            forceStopIndex = callIndex;
        }
        if (line.Contains(String("--ps 'name' 'x' --pi 'count' 3"))) {
            parameterIndex = callIndex;
        }
    }
    REQUIRE(forceStopIndex < calls.Count());
    REQUIRE(parameterIndex < calls.Count());
    CHECK(parameterIndex > forceStopIndex);
}

TEST_CASE(AppLaunchUsesTheConfirmedPidSnapshot) {
    FakeDeveco fake("AppLaunchSinglePidProbe");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(
        R"({"match":"aa start","output":"start ability successfully.\n"},)"
        R"({"match":"pidof","output":"77\n","uses":1},{"match":"pidof","output":"[Fail]second probe"})").Data());
    const ToolResult result = CallTool(CreateAppLaunchTool(FakeLocalPortOwner),
        R"({"app":"com.example.demo","ability":"EntryAbility"})", &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    CHECK(DataOf(result).GetBoolean("running"));
    CHECK_INTEGER(fake.HdcCalls().Count(), 3);
}

TEST_CASE(AppLaunchNotRunning) {
    FakeDeveco fake("AppLaunchNotRunning");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(
        "{\"match\":\"pidof\",\"output\":\"\"},"
        "{\"match\":\"aa start\",\"output\":\"start ability successfully.\\n\"}").Data());
    const ToolResult result = CallTool(
        CreateAppLaunchTool(FakeLocalPortOwner), "{\"app\":\"com.example.demo\",\"ability\":\"EntryAbility\"}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(!data.GetBoolean(String("running"), true));
    CHECK(data.Find(String("hint")) != nullptr);
}

TEST_CASE(AppLaunchRejectsBadInput) {
    FakeDeveco fake("AppLaunchRejectsBadInput");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(deviceListRule);
    const ToolResult nameResult = CallTool(
        CreateAppLaunchTool(FakeLocalPortOwner), "{\"app\":\"a b\"}", &fake.Settings(), nullptr);
    CHECK(nameResult.IsError());
    CHECK(TextOf(nameResult).StartsWith(String("The name of the app is not valid")));
    const ToolResult parameterResult = CallTool(
        CreateAppLaunchTool(FakeLocalPortOwner), "{\"app\":\"com.example.demo\",\"parameters\":{\"values\":[1]}}", &fake.Settings(), nullptr);
    CHECK(parameterResult.IsError());
    CHECK_INTEGER(fake.HdcCalls().Count(), 0u);
}

TEST_CASE(AppStopSucceeds) {
    FakeDeveco fake("AppStopSucceeds");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(
        "{\"match\":\"force-stop\",\"output\":\"force stop process successfully.\\n\"}").Data());
    const ToolResult result = CallTool(
        CreateAppStopTool(FakeLocalPortOwner), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean(String("stopped"), false));
    CHECK_TEXT(data.GetText(String("app")).Data(), "com.example.demo");
}

TEST_CASE(AppStopFails) {
    FakeDeveco fake("AppStopFails");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(
        "{\"match\":\"force-stop\",\"output\":\"error: failed to force stop process.\\nError Code:10104002  Error Message:x\"}").Data());
    const ToolResult result = CallTool(
        CreateAppStopTool(FakeLocalPortOwner), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("The app could not be stopped: Error Code:10104002")));
}

TEST_CASE(AppInfoListWithFilter) {
    FakeDeveco fake("AppInfoListWithFilter");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(DumpListRuleText()).Data());
    const ToolResult result = CallTool(
        CreateAppInfoTool(), "{\"filter\":\"EXAMPLE\"}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger(String("count"), -1), 1);
    const JsonValue* apps = data.Find(String("apps"));
    REQUIRE(apps != nullptr);
    REQUIRE(apps->Count() == 1);
    CHECK_TEXT(apps->ItemAt(0).AsText().Data(), "com.example.demo");
}

TEST_CASE(AppInfoRejectsListenerChangedDuringDetails) {
    FakeDeveco fake("AppInfoChangedListener");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(RulesText(DumpDetailsRuleText() + String(",{\"match\":\"pidof\",\"output\":\"56\"}")).Data());
    static const FakeDeveco* observed = nullptr;
    observed = &fake;
    fake.Settings().deviceOwner = [](uint16_t port) {
        PortOwner owner = FakeLocalPortOwner(port);
        if (observed->HdcCalls().Count() > 1) {
            ++owner.created;
        }
        return owner;
    };
    const ToolResult reply = CallTool(CreateAppInfoTool(), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    observed = nullptr;
    CHECK(reply.IsError());
    CHECK_INTEGER(fake.HdcCalls().Count(), 2u);
}

TEST_CASE(AppInfoRejectsMissingOrDifferentBundle) {
    FakeDeveco fake("AppInfoWrongBundle");
    REQUIRE(fake.IsReady());
    const char* responses[] = {
        R"({"match":"bm dump -n","output":"{}"})",
        R"({"match":"bm dump -n","output":"{\"name\":\"com.example.other\"}"})"
    };
    for (const char* response : responses) {
        fake.SetHdcRules(RulesText(String(response) + R"(,{"match":"pidof","output":"56"})").Data());
        const ToolResult reply = CallTool(CreateAppInfoTool(), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
        CHECK(reply.IsError());
        CHECK(TextOf(reply).Contains("requested bundle"));
        CHECK(!fake.HdcCalls().Serialize().Contains("pidof"));
    }
}

TEST_CASE(AppInfoOneApp) {
    FakeDeveco fake("AppInfoOneApp");
    REQUIRE(fake.IsReady());
    const String detailsRules = DumpDetailsRuleText() + String(",") + String("{\"match\":\"pidof\",\"output\":\"\"}");
    fake.SetHdcRules(RulesText(detailsRules).Data());
    const ToolResult result = CallTool(
        CreateAppInfoTool(), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger(String("versionCode"), -1), 5);
    CHECK(!data.GetBoolean(String("running"), true));
    CHECK_TEXT(data.GetText(String("mainAbility")).Data(), "EntryAbility");
}

}  // namespace HarmonyMcp
