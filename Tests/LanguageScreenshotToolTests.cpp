#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Core/SystemLock.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/LanguageScreenshotTool.h"
#include "Tools/ToolSupport.h"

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
    // Each requested locale is verified after switching and immediately before capture.
    AddRule(rules, "param get persist.global.locale", String("ar\n"), 2);
    AddRule(rules, "param get persist.global.locale", String("zh-Hans\n"), 2);
    AddRule(rules, "param get persist.global.locale", String("en-Latn-US\n"));
    AddRule(rules, "param get persist.global.language", String("zh-Hans\n"));
    AddRule(rules, "bm dump -n", DumpDetailsOutput());
    AddRule(rules, "aa force-stop", String("force stop process successfully.\n"));
    AddRule(rules, "aa start", String("start ability successfully."));
    AddRule(rules, "pidof", String("77"));
    AddRule(rules, "hidumper",
            String("demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nTotal window num: 1\nharmonyMcpProcesses\n77 ") + bundleName + String("\n"));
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

const Configuration* languageConfiguration = nullptr;

PortOwner FakePortOwner(uint16_t port) {
    PortOwner owner;
    owner.found = true;
    owner.processId = 7;
    owner.executable = languageConfiguration->EmulatorPath();
    owner.arguments.Push(owner.executable);
    owner.arguments.Push("-instancePath");
    owner.arguments.Push(languageConfiguration->emulatorInstancePath);
    owner.arguments.Push("-hdcport");
    owner.arguments.Push(String::FromInteger(port));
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

// Trigger at a recorded operation instead of relying on a race with the job thread.
struct LanguageInterruption {
    const FakeDeveco& fake;
    const char* afterCall;
    JobManager* cancel;
};

const LanguageInterruption* interruption = nullptr;

PortOwner InterruptedOwner(uint16_t port) {
    PortOwner owner = FakePortOwner(port);
    if (HasCallContaining(interruption->fake.HdcCalls(), interruption->afterCall) ||
        HasCallContaining(interruption->fake.EmulatorCalls(), interruption->afterCall)) {
        if (interruption->cancel) {
            interruption->cancel->CancelAll();
        } else {
            ++owner.processId;
        }
    }
    return owner;
}

void CheckInterruptedScreenshots(const char* name, const char* afterCall, bool cancel, bool locked = false) {
    FakeDeveco fake(name);
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    const String folder = fake.Settings().projectRoots[0];
    JsonValue args = ArgumentsWithLanguages("com.example.demo", folder.Data());
    args.SetInteger("settleSeconds", 1);
    JsonValue rules = HdcRules("com.example.demo");
    if (cancel) {
        // Cancellation immediately after the first command skips its verification read.
        rules = JsonValue::NewArray();
        AddRule(rules, "list targets", "127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n");
        AddRule(rules, "param get persist.global.locale", "en-Latn-US\n");
        AddRule(rules, "bm dump -n", DumpDetailsOutput());
    }
    const String text = rules.Serialize();
    fake.SetHdcRules(locked ? text.Replace("start ability successfully.", "Error Code: 10106102").Data() : text.Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());
    JobManager jobs;
    const LanguageInterruption trigger{fake, afterCall, cancel ? &jobs : nullptr};
    interruption = &trigger;
    const ToolResult reply = CallTool(CreateI18nScreenshotsTool(InterruptedOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(reply.IsError());
    const JsonValue data = DataOf(reply);
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    CHECK(!FileExists(JoinPath(folder, "com.example.demo-ar.jpg")));
    CHECK_INTEGER(CountContentItemsOfType(reply, "image"), 0);
    const JsonValue calls = fake.EmulatorCalls();
    if (cancel) {
        CHECK_TEXT(data.GetText("state").Data(), "cancelled");
        if (String(afterCall) == "param get persist.global.locale") {
            CHECK_INTEGER(calls.Count(), 0);
            CHECK(result->Find("languageRestored") == nullptr);
        } else {
            CHECK_INTEGER(calls.Count(), 2);
            CHECK(CallLine(calls, 1).Contains("-osLanguage en_US"));
            CHECK(result->GetBoolean("languageRestored"));
        }
    } else {
        CHECK_INTEGER(calls.Count(), 1);
        CHECK(!result->GetBoolean("languageRestored", true));
        CHECK(result->GetText("restoreProblem").Contains("changed"));
        CHECK(HasCallContaining(fake.HdcCalls(), afterCall) || HasCallContaining(calls, afterCall));
        if (String(afterCall) == "-osLanguage ar") {
            CHECK(!HasCallContaining(fake.HdcCalls(), "aa force-stop"));
        }
        if (String(afterCall) == "aa force-stop") {
            CHECK(!HasCallContaining(fake.HdcCalls(), "aa start"));
        }
        if (String(afterCall) == "aa start") {
            CHECK(!HasCallContaining(fake.HdcCalls(), "dircFling"));
            CHECK(!HasCallContaining(fake.HdcCalls(), "snapshot_display"));
        }
    }
}

}  // namespace

TEST_CASE(LanguageScreenshotsOnlyRestoreAfterStartedSwitch) {
    CheckInterruptedScreenshots("CancelBeforeSwitch", "param get persist.global.locale", true);
    CheckInterruptedScreenshots("CancelAfterSwitch", "-osLanguage ar", true);
}

namespace {

void CheckWindowRecovery(const char* name, bool exited, bool staysMissing, bool covered) {
    FakeDeveco fake(name);
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "param get persist.global.locale", "en-Latn-US\n", 1);
    AddRule(rules, "param get persist.global.locale", "ar\n", covered ? 1 : (exited && !staysMissing ? 3 : 2));
    AddRule(rules, "param get persist.global.locale", "en-Latn-US\n");
    AddRule(rules, "sleep 1; pidof", "77");
    if (exited) {
        JsonValue gone = JsonValue::NewObject();
        gone.SetText("match", "pidof");
        gone.SetInteger("shellExitCode", 1);
        rules.Push(Move(gone));
    }
    if (covered) {
        AddRule(rules, "hidumper",
            "demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\n"
            "dialog 0 78 63 1 102 0 120 0 [ 10 5 20 10 ] [ 0 0 ]\n"
            "Total window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n78 com.example.other\n");
    } else {
        AddRule(rules, "hidumper",
            "other 0 78 63 1 102 0 120 0 [ 10 5 20 10 ] [ 0 0 ]\n"
            "Total window num: 1\nharmonyMcpProcesses\n78 com.example.other\n", staysMissing ? 0 : 2);
    }
    const JsonValue defaults = HdcRules("com.example.demo");
    for (size_t i = 0; i < defaults.Count(); ++i) {
        rules.Push(defaults.ItemAt(i));
    }
    fake.SetHdcRules(rules.Serialize().Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());
    JsonValue args = ArgumentsWithLanguages("com.example.demo", fake.Settings().projectRoots[0].Data());
    JsonValue languages = JsonValue::NewArray();
    languages.Push(JsonValue::FromText("ar"));
    args.Set("languages", Move(languages));
    args.SetInteger("settleSeconds", 1);
    JobManager jobs;
    const ToolResult reply = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    const JsonValue data = DataOf(reply);
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    const JsonValue calls = fake.HdcCalls();
    size_t launches = 0;
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).Contains("aa start")) {
            ++launches;
        }
    }
    CHECK_INTEGER(launches, exited ? 2 : 1);
    CHECK(result->GetBoolean("languageRestored"));
    if (covered || staysMissing) {
        CHECK(reply.IsError());
        CHECK(result->GetText("problem").Contains(covered ? "cover" : "exited again"));
        CHECK(!HasCallContaining(calls, "snapshot_display"));
    } else {
        REQUIRE(!reply.IsError());
        REQUIRE(result->Find("pictures") != nullptr);
        CHECK(result->Find("pictures")->ItemAt(0).GetBoolean("relaunched") == exited);
    }
}

}  // namespace

TEST_CASE(LanguageScreenshotsWaitForLateWindow) {
    CheckWindowRecovery("WaitForLateWindow", false, false, false);
}

TEST_CASE(LanguageScreenshotsRelaunchOnceAfterExit) {
    CheckWindowRecovery("RelaunchAfterExit", true, false, false);
}

TEST_CASE(LanguageScreenshotsBoundRelaunchAndRestore) {
    CheckWindowRecovery("BoundRelaunch", true, true, false);
}

TEST_CASE(LanguageScreenshotsNeverRelaunchCoveredWindow) {
    CheckWindowRecovery("NoRelaunchCovered", false, false, true);
}

TEST_CASE(LanguageScreenshotsRestoreAfterFailedStopWithRunningApp) {
    FakeDeveco fake("LanguageScreenshotsRestoreAfterFailedStopWithRunningApp");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    const String folder = fake.Settings().projectRoots[0];
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", "127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n");
    AddRule(rules, "bm dump -n", DumpDetailsOutput());
    AddRule(rules, "param get persist.global.locale", "en-Latn-US\n", 1);
    AddRule(rules, "param get persist.global.locale", "ar\n", 1);
    AddRule(rules, "param get persist.global.locale", "en-Latn-US\n");
    AddRule(rules, "aa force-stop", "[Fail] permission denied\n");
    AddRule(rules, "pidof", "77\n");
    AddRule(rules, "aa start", "start ability successfully.");
    fake.SetHdcRules(rules.Serialize().Data());
    fake.SetEmulatorRules(LanguageEmulatorRules().Serialize().Data());
    JobManager jobs;
    const JsonValue args = ArgumentsWithLanguages("com.example.demo", folder.Data());
    const ToolResult reply = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(reply.IsError());
    const JsonValue data = DataOf(reply);
    CHECK_TEXT(data.GetText("state").Data(), "failed");
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    CHECK_TEXT(result->GetText("originalLanguage").Data(), "en-Latn-US");
    CHECK(result->GetBoolean("languageRestored"));
    CHECK(HasCallContaining(fake.HdcCalls(), "aa force-stop"));
    CHECK(!HasCallContaining(fake.HdcCalls(), "aa start"));
    CHECK(!HasCallContaining(fake.HdcCalls(), "snapshot_display"));
    CHECK(!FileExists(JoinPath(folder, "com.example.demo-ar.jpg")));
    const JsonValue calls = fake.EmulatorCalls();
    REQUIRE(calls.Count() == 2);
    CHECK(CallLine(calls, 0).Contains("-osLanguage ar"));
    CHECK(CallLine(calls, 1).Contains("-osLanguage en_US"));
}

TEST_CASE(LanguageScreenshotsRejectReplacedDevice) {
    CheckInterruptedScreenshots("ReplaceBeforeStop", "-osLanguage ar", false);
    CheckInterruptedScreenshots("ReplaceBeforeLaunch", "aa force-stop", false);
    CheckInterruptedScreenshots("ReplaceBeforeCapture", "aa start", false);
    CheckInterruptedScreenshots("ReplaceBeforeUnlock", "aa start", false, true);
    CheckInterruptedScreenshots("ReplaceDuringCapture", "snapshot_display", false);
}

TEST_CASE(LanguageScreenshotsRejectConflictingLocaleAfterFallback) {
    FakeDeveco fake("LanguageScreenshotsRejectConflictingLocaleAfterFallback");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", "127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n");
    AddRule(rules, "bm dump -n", DumpDetailsOutput());
    AddRule(rules, "param get persist.global.locale", "Get parameter \"persist.global.locale\" fail! errNum is:1002!\n", 5);
    JsonValue slow = JsonValue::NewObject();
    slow.SetText("match", "param get persist.global.locale");
    slow.SetText("output", "en-Latn-GB\n");
    slow.SetInteger("delayMilliseconds", 1000);
    rules.Push(slow);
    AddRule(rules, "param get persist.global.language", "en-Latn-US\n");
    fake.SetHdcRules(rules.Serialize().Data());
    fake.SetEmulatorRules(R"json([{"match":"-osLanguage ar","exitCode":1},{"match":"-osLanguage en_US"}])json");
    JobManager jobs;
    const JsonValue args = ArgumentsWithLanguages("com.example.demo", fake.Settings().projectRoots[0].Data());
    const uint64_t started = GetTickCount64();
    const ToolResult reply = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    // Five initial probes plus the shared ten-second cleanup budget and process overhead.
    CHECK(GetTickCount64() - started < 22000);
    CHECK(reply.IsError());
    const JsonValue data = DataOf(reply);
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    CHECK_TEXT(result->GetText("originalLanguage").Data(), "en-Latn-US");
    CHECK(!result->GetBoolean("languageRestored", true));
    CHECK(result->GetText("restoreProblem").Contains("not verified"));
    CHECK(HasCallContaining(fake.EmulatorCalls(), "-osLanguage en_US"));
}

TEST_CASE(LanguageScreenshotsReadAbilityOnlyAfterDeviceLock) {
    FakeDeveco fake("LanguageScreenshotsReadAbilityOnlyAfterDeviceLock");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    fake.SetHdcRules(HdcRules("com.example.demo").Serialize().Data());
    SystemLock held(DeviceLockName("127.0.0.1:5555"));
    REQUIRE(held.Lock(0, nullptr) == LockOutcome::Locked);
    JobManager jobs;
    const JsonValue args = ArgumentsWithLanguages("com.example.demo", fake.Settings().projectRoots[0].Data());
    const ToolResult reply = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(reply.IsError());
    CHECK(TextOf(reply).Contains("Cannot reserve the device"));
    CHECK(!HasCallContaining(fake.HdcCalls(), "bm dump -n"));
    CHECK_INTEGER(fake.EmulatorCalls().Count(), 0);
}

TEST_CASE(LanguageScreenshotsAttachmentsUseCapturedBytes) {
    FakeDeveco fake("LanguageScreenshotsAttachmentsUseCapturedBytes");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    const String folder = fake.Settings().projectRoots[0];
    const String first = JoinPath(folder, "com.example.demo-ar.jpg");
    JsonValue args = ArgumentsWithLanguages("com.example.demo", folder.Data());
    args.SetInteger("settleSeconds", 1);
    fake.SetHdcRules(HdcRules("com.example.demo").Serialize().Data());
    JsonValue rules = JsonValue::NewArray();
    JsonValue restore = JsonValue::NewObject();
    JsonValue replace = JsonValue::NewObject();
    replace.SetText("path", first);
    replace.SetText("content", "replacement");
    restore.SetText("match", "-osLanguage en_US");
    restore.Set("writeFile", Move(replace));
    rules.Push(Move(restore));
    AddRule(rules, "-osLanguage", "Scenario simulation success.");
    fake.SetEmulatorRules(rules.Serialize().Data());
    JobManager jobs;
    CHECK(!CreateI18nScreenshotsTool(FakePortOwner)->Describe().idempotent);
    const ToolResult reply = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    REQUIRE(!reply.IsError());
    uint32_t error = 0;
    String text;
    REQUIRE(ReadWholeFile(first, 100, text, error));
    CHECK_TEXT(text.Data(), "replacement");
    CHECK_INTEGER(CountContentItemsOfType(reply, "image"), 2);
    const String firstImage = reply.Content().ItemAt(1).GetText("data");
    CHECK(firstImage.StartsWith("/9j/"));
    CHECK(firstImage == reply.Content().ItemAt(2).GetText("data"));
    CHECK(!DataOf(reply).Serialize().Contains(firstImage));
}

TEST_CASE(LanguageScreenshots) {
    FakeDeveco fake("LanguageScreenshots");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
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

TEST_CASE(LanguageScreenshotsPreserveExisting) {
    FakeDeveco fake("LanguageScreenshotsPreserveExisting");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    const String folder = fake.Settings().projectRoots[0];
    fake.SetHdcRules(HdcRules("com.example.demo").Serialize().Data());
    const String existing = JoinPath(folder, "com.example.demo-ar.jpg");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(folder, error));
    REQUIRE(WriteWholeFile(existing, "original", error));
    const JsonValue args = ArgumentsWithLanguages("com.example.demo", folder.Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("overwrite=true"));
    CHECK(fake.EmulatorCalls().Count() == 0);
    String bytes;
    REQUIRE(ReadWholeFile(existing, 64, bytes, error));
    CHECK_TEXT(bytes.Data(), "original");
}

TEST_CASE(LanguageScreenshotsRefuseUnrepresentableRegion) {
    FakeDeveco fake("LanguageScreenshotsRefuseUnrepresentableRegion");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    fake.SetHdcRules(HdcRules("com.example.demo").Serialize().Replace("en-Latn-US", "en-Latn-GB").Data());
    const JsonValue args = ArgumentsWithLanguages("com.example.demo", fake.Settings().projectRoots[0].Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("en-Latn-GB"));
    CHECK(fake.EmulatorCalls().Count() == 0);
}

TEST_CASE(LanguageScreenshotsRetryLocaleBeforeFallback) {
    FakeDeveco fake("LanguageScreenshotsRetryLocaleBeforeFallback");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", "127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n");
    AddRule(rules, "param get persist.global.locale", "[Fail] timeout\n", 1);
    AddRule(rules, "param get persist.global.locale", "en-GB\n");
    AddRule(rules, "param get persist.global.language", "en\n");
    AddRule(rules, "bm dump -n", DumpDetailsOutput());
    fake.SetHdcRules(rules.Serialize().Data());
    JobManager jobs;
    const JsonValue args = ArgumentsWithLanguages("com.example.demo", fake.Settings().projectRoots[0].Data());
    const ToolResult result = CallTool(CreateI18nScreenshotsTool(FakePortOwner), args.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("en-GB"));
    CHECK(!HasCallContaining(fake.HdcCalls(), "persist.global.language"));
    CHECK(fake.EmulatorCalls().Count() == 0);
}

TEST_CASE(LanguageScreenshotsWrongDevice) {
    FakeDeveco fake("LanguageScreenshotsWrongDevice");
    REQUIRE(fake.IsReady());
    languageConfiguration = &fake.Settings();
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
    languageConfiguration = &fake.Settings();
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
    languageConfiguration = &fake.Settings();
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
    languageConfiguration = &fake.Settings();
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
