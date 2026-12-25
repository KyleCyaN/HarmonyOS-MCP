#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/LanguageScreenshotTool.h"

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

String DumpDetailsOutput() {
    return String("com.example.demo:\n"
        "{\"name\":\"com.example.demo\",\"versionName\":\"1.0.0\",\"versionCode\":5,"
        "\"entryModuleName\":\"entry\",\"reqPermissions\":[\"p\"],"
        "\"hapModuleInfos\":[{\"name\":\"entry\",\"mainAbility\":\"EntryAbility\","
        "\"abilityInfos\":[]}]}");
}

// Rules in the documented order: device list, language parameter, app details, stop, start, process, windows, picture.
JsonValue HdcRules(const String& bundleName) {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    AddRule(rules, "param get persist.global.locale", String("en-Latn-US\n"), 1);
    AddRule(rules, "param get persist.global.locale", String("ar\n"), 1);
    AddRule(rules, "param get persist.global.locale", String("zh-Hans\n"), 1);
    AddRule(rules, "param get persist.global.locale", String("en-Latn-US\n"));
    AddRule(rules, "param get persist.global.language", String("zh-Hans\n"));
    AddRule(rules, "bm dump -n", DumpDetailsOutput());
    AddRule(rules, "aa force-stop", String("force stop process successfully.\n"));
    AddRule(rules, "aa start", String("start ability successfully."));
    AddRule(rules, "pidof", String("77"));
    AddRule(rules, "hidumper",
            String("demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nharmonyMcpProcesses\n77 ") + bundleName + String("\n"));
    AddRule(rules, "snapshot_display", String("success\nharmonyMcpFile\n") + String(capturedImageBase64));
    AddRule(rules, "", String());
    return rules;
}

JsonValue LanguageEmulatorRules() {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "osLanguage", String("Scenario simulation success."));
    AddRule(rules, "", String());
    return rules;
}

PortOwner FakePortOwner(uint16_t port) {
    PortOwner owner;
    owner.found = true;
    owner.processId = 7;
    owner.arguments.Push(String("F:\\Emulator.exe"));
    owner.arguments.Push(String("-start"));
    owner.arguments.Push(port == 5555 ? String("Computer") : String("Other"));
    return owner;
}

JsonValue ArgumentsWithLanguages(const char* app, const char* saveTo) {
    JsonValue languages = JsonValue::NewArray();
    languages.Push(JsonValue::FromText(String("ar")));
    languages.Push(JsonValue::FromText(String("zh_CN")));
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("emulator"), String("Computer"));
    arguments.SetText(String("app"), String(app));
    arguments.Set(String("languages"), Move(languages));
    arguments.SetText(String("saveTo"), String(saveTo));
    return arguments;
}

size_t CountContentItemsOfType(const ToolResult& result, const char* typeName) {
    size_t count = 0;
    const JsonValue content = result.Content();
    for (size_t i = 0; i < content.Count(); ++i) {
        if (content.ItemAt(i).GetText(String("type")) == String(typeName)) {
            ++count;
        }
    }
    return count;
}

bool HasCallContaining(const JsonValue& calls, const char* text) {
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).Contains(String(text))) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE(LanguageScreenshots) {
    FakeDeveco fake("LanguageScreenshots");
    REQUIRE(fake.IsReady());
    const String bundleName = String("com.example.demo");
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());

    const String saveTo = JoinPath(fake.Settings().projectRoots[0], String("pictures"));
    JsonValue arguments = ArgumentsWithLanguages(bundleName.Data(), saveTo.Data());
    arguments.SetInteger(String("settleSeconds"), 1);

    JobManager jobs;
    const ToolResult result = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), arguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("state")).Data(), "succeeded");
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    const JsonValue* pictures = jobResult->Find(String("pictures"));
    REQUIRE(pictures != nullptr);
    CHECK_INTEGER(pictures->Count(), 2);
    CHECK(jobResult->GetBoolean(String("languageRestored")));
    CHECK(FileExists(JoinPath(saveTo, String("com.example.demo-ar.jpg"))));
    CHECK(FileExists(JoinPath(saveTo, String("com.example.demo-zh_CN.jpg"))));
    CHECK_INTEGER(CountContentItemsOfType(result, "image"), 2);

    const JsonValue calls = fake.EmulatorCalls();
    CHECK(HasCallContaining(calls, "-osLanguage ar"));
    CHECK(HasCallContaining(calls, "-osLanguage zh_CN"));
    CHECK(HasCallContaining(calls, "-osLanguage en_US"));
    CHECK(CallLine(calls, calls.Count() - 1).Contains(String("-osLanguage en_US")));
}

TEST_CASE(LanguageScreenshotsWrongDevice) {
    FakeDeveco fake("LanguageScreenshotsWrongDevice");
    REQUIRE(fake.IsReady());
    const String bundleName = String("com.example.demo");

    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    AddRule(rules, "param get persist.global.locale", String("Get parameter \"persist.global.locale\" fail! errNum is:1002!\n"));
    AddRule(rules, "param get persist.global.language", String("en-Latn-US\n"));
    AddRule(rules, "bm dump -n", DumpDetailsOutput());
    AddRule(rules, "aa force-stop", String("force stop process successfully.\n"));
    AddRule(rules, "aa start", String("start ability successfully."));
    AddRule(rules, "pidof", String("77"));
    AddRule(rules, "hidumper", String("harmonyMcpProcesses\n"));
    AddRule(rules, "snapshot_display", String("success\nharmonyMcpFile\n"));
    AddRule(rules, "", String());
    fake.SetHdcRules(rules.Serialize().Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());

    JsonValue languages = JsonValue::NewArray();
    languages.Push(JsonValue::FromText(String("ko")));
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("emulator"), String("Computer"));
    arguments.SetText(String("app"), bundleName);
    arguments.Set(String("languages"), Move(languages));
    arguments.SetText(String("saveTo"), JoinPath(fake.Settings().projectRoots[0], String("pictures")));
    arguments.SetInteger(String("settleSeconds"), 1);

    JobManager jobs;
    const ToolResult result = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), arguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK(jobResult->GetText(String("problem")).StartsWith(
        String("The device 127.0.0.1:5555 did not change to the language ko.")));
    CHECK(jobResult->GetBoolean(String("languageRestored")));
}

TEST_CASE(LanguageScreenshotsUnknownLanguage) {
    FakeDeveco fake("LanguageScreenshotsUnknownLanguage");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"));
    AddRule(rules, "param get persist.global.locale", String("de-Latn-DE\n"));
    AddRule(rules, "bm dump -n", DumpDetailsOutput());
    AddRule(rules, "", String());
    fake.SetHdcRules(rules.Serialize().Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());

    const JsonValue arguments = ArgumentsWithLanguages(
        "com.example.demo", JoinPath(fake.Settings().projectRoots[0], String("pictures")).Data());
    JobManager jobs;
    const ToolResult result = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), arguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK(jobResult->GetText(String("problem")).StartsWith(String("The present language of the device could not be restored later")));
    CHECK_TEXT(jobResult->GetText(String("originalLanguage")).Data(), "de-Latn-DE");
    CHECK(!HasCallContaining(fake.EmulatorCalls(), "-osLanguage"));
}

TEST_CASE(LanguageScreenshotsChecks) {
    FakeDeveco fake("LanguageScreenshotsChecks");
    REQUIRE(fake.IsReady());
    const String bundleName = String("com.example.demo");
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());
    JobManager jobs;

    JsonValue duplicateLanguages = JsonValue::NewArray();
    duplicateLanguages.Push(JsonValue::FromText(String("ar")));
    duplicateLanguages.Push(JsonValue::FromText(String("ar")));
    JsonValue duplicateArguments = JsonValue::NewObject();
    duplicateArguments.SetText(String("emulator"), String("Computer"));
    duplicateArguments.SetText(String("app"), bundleName);
    duplicateArguments.Set(String("languages"), Move(duplicateLanguages));
    duplicateArguments.SetText(String("saveTo"), JoinPath(fake.Settings().projectRoots[0], String("pictures")));
    const ToolResult duplicateResult = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), duplicateArguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(duplicateResult.IsError());
    CHECK_TEXT(TextOf(duplicateResult).Data(), "The language ar is listed twice.");

    JsonValue outsideLanguages = JsonValue::NewArray();
    outsideLanguages.Push(JsonValue::FromText(String("ar")));
    JsonValue outsideArguments = JsonValue::NewObject();
    outsideArguments.SetText(String("emulator"), String("Computer"));
    outsideArguments.SetText(String("app"), bundleName);
    outsideArguments.Set(String("languages"), Move(outsideLanguages));
    outsideArguments.SetText(String("saveTo"), String("C:\\Windows\\Temp\\pictures"));
    const ToolResult outsideResult = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), outsideArguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(outsideResult.IsError());
    CHECK(TextOf(outsideResult).Contains(String("outside of the allowed project directories")));

    JsonValue badAppLanguages = JsonValue::NewArray();
    badAppLanguages.Push(JsonValue::FromText(String("ar")));
    JsonValue badAppArguments = JsonValue::NewObject();
    badAppArguments.SetText(String("emulator"), String("Computer"));
    badAppArguments.SetText(String("app"), String("1x"));
    badAppArguments.Set(String("languages"), Move(badAppLanguages));
    badAppArguments.SetText(String("saveTo"), JoinPath(fake.Settings().projectRoots[0], String("pictures")));
    const ToolResult badAppResult = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), badAppArguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(badAppResult.IsError());
    CHECK_TEXT(TextOf(badAppResult).Data(), "The name of the app is not valid: 1x");
}

TEST_CASE(LanguageScreenshotsOtherEmulator) {
    FakeDeveco fake("LanguageScreenshotsOtherEmulator");
    REQUIRE(fake.IsReady());
    const String bundleName = String("com.example.demo");
    fake.SetHdcRules(HdcRules(bundleName).Serialize().Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());
    JobManager jobs;

    JsonValue wrongDeviceLanguages = JsonValue::NewArray();
    wrongDeviceLanguages.Push(JsonValue::FromText(String("ar")));
    JsonValue wrongDeviceArguments = JsonValue::NewObject();
    wrongDeviceArguments.SetText(String("emulator"), String("Computer"));
    wrongDeviceArguments.SetText(String("device"), String("127.0.0.1:6000"));
    wrongDeviceArguments.SetText(String("app"), bundleName);
    wrongDeviceArguments.Set(String("languages"), Move(wrongDeviceLanguages));
    wrongDeviceArguments.SetText(String("saveTo"), JoinPath(fake.Settings().projectRoots[0], String("pictures")));
    const ToolResult wrongDeviceResult = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), wrongDeviceArguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(wrongDeviceResult.IsError());
    CHECK_TEXT(TextOf(wrongDeviceResult).Data(),
               "The device 127.0.0.1:6000 does not belong to the emulator Computer.");

    JsonValue unknownLanguages = JsonValue::NewArray();
    unknownLanguages.Push(JsonValue::FromText(String("ar")));
    JsonValue unknownArguments = JsonValue::NewObject();
    unknownArguments.SetText(String("emulator"), String("Phone"));
    unknownArguments.SetText(String("app"), bundleName);
    unknownArguments.Set(String("languages"), Move(unknownLanguages));
    unknownArguments.SetText(String("saveTo"), JoinPath(fake.Settings().projectRoots[0], String("pictures")));
    const ToolResult unknownResult = CallTool(
        CreateI18nScreenshotsTool(FakePortOwner), unknownArguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(unknownResult.IsError());
    CHECK_TEXT(TextOf(unknownResult).Data(), "No connected device belongs to the emulator Phone. Start it with emulator_start.");

    CHECK(!HasCallContaining(fake.EmulatorCalls(), "osLanguage"));
}

}  // namespace HarmonyMcp
