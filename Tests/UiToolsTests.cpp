#include "TestFramework.h"

#include "Adapters/UiInspector.h"
#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/SystemLock.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/UiTools.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const deviceListOutput = "127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n";
const char* const emptyTree = "{\"attributes\":{\"type\":\"\"},\"children\":[]}";
const char* const sampleTree =
    "{\"attributes\":{\"type\":\"\",\"bounds\":\"[0,0][3120,2080]\"},\"children\":["
    "{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\",\"bounds\":\"[515,281][2605,1675]\"},\"children\":["
    "{\"attributes\":{\"type\":\"Column\",\"bounds\":\"[515,281][2605,1675]\"},\"children\":["
    "{\"attributes\":{\"type\":\"Button\",\"id\":\"add\",\"text\":\"Add\",\"clickable\":\"true\",\"enabled\":\"true\",\"bounds\":\"[1501,1063][1619,1139]\"},\"children\":[]}"
    "]}]}]}";
const char* const windowOutput =
    "demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\n"
    "SCBDesktop4 0 78 7 2001 1 0 2 0 [ 0 0 40 20 ] [ 0 0 ]\n"
    "Focus window: 62\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n78 com.ohos.sceneboard\n";
const char* const pictureData =
    "iVBORw0KGgoAAAANSUhEUgAAACgAAAAUCAIAAABwJOjsAAAAJ0lEQVR42mP4z8BANqJA63+GUYtHLR61eNTiUYtHLR61eNTikWMxAGDtHQ7V1k7XAAAAAElFTkSuQmCC";

JsonValue MakeRule(const String& match, const String& output) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), match);
    rule.SetText(String("output"), output);
    return rule;
}

JsonValue MakeDeviceRule() {
    return MakeRule(String("list targets"), String(deviceListOutput));
}

JsonValue MakeNamedDeviceRule(const String& deviceSerial) {
    return MakeRule(String("list targets"), deviceSerial + String("\t\tTCP\tConnected\tlocalhost\thdc\n"));
}

String TreeOutput(const String& tree) {
    return String("DumpLayout saved to:/x\nharmonyMcpFile\n") + tree;
}

String PictureOutput() {
    return String("success: snapshot display 0\nharmonyMcpFile\n") + String(pictureData);
}

String MemberText(const JsonValue& object, const char* name) {
    const JsonValue* member = object.Find(String(name));
    if (member == nullptr) {
        return String();
    }
    return member->AsText();
}

struct WaitCall {
    const Configuration* configuration = nullptr;
    const Event* cancellation = nullptr;
    const char* argumentsText = "{}";
    ToolResult result;
};

void RunWaitCall(void* rawCall) {
    WaitCall* call = static_cast<WaitCall*>(rawCall);
    JsonValue parsedArguments;
    JsonParseError error;
    if (!ParseJson(String(call->argumentsText), parsedArguments, error)) {
        return;
    }
    ToolContext context;
    context.configuration = call->configuration;
    context.cancellation = call->cancellation;
    OwnedPointer<Tool> tool = CreateUiWaitTool();
    call->result = tool->Execute(parsedArguments, context);
}

size_t CountTreeCalls(const FakeDeveco& fake) {
    const JsonValue calls = fake.HdcCalls();
    size_t count = 0;
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).Contains(String("uitest dumpLayout"))) {
            ++count;
        }
    }
    return count;
}

}  // namespace

TEST_CASE(UiReadToolsRejectExplicitEmptyFilters) {
    FakeDeveco fake("UiReadToolsRejectExplicitEmptyFilters");
    REQUIRE(fake.IsReady());
    CHECK(CallTool(CreateUiTreeTool(), R"({"app":""})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiTreeTool(), R"({"device":" "})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiWaitTool(), R"({"id":"add","app":""})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiWaitTool(), R"({"id":"add","text":"  "})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiScreenshotTool(), R"({"app":""})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiScreenshotTool(), R"({"device":""})", &fake.Settings(), nullptr).IsError());
    CHECK_INTEGER(fake.HdcCalls().Count(), 0u);
}

TEST_CASE(UiTreeAndWaitEnforceReturnedScope) {
    FakeDeveco fake("UiTreeAndWaitEnforceReturnedScope");
    REQUIRE(fake.IsReady());
    const String tree = String("[") + sampleTree + "," +
        String(sampleTree).Replace("com.example.demo", "com.example.other").Replace("Add", "Private") + "," +
        String(sampleTree).Replace("\"62\"", "\"63\"").Replace("Add", "Wrong window") + "]";
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule("dumpLayout", TreeOutput(tree)));
    fake.SetHdcRules(rules.Serialize().Data());
    const ToolResult result = CallTool(CreateUiTreeTool(), R"({"app":"com.example.demo","windowId":62,"all":true})",
        &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    CHECK_INTEGER(DataOf(result).GetInteger("controlCount"), 3);
    CHECK(!TextOf(result).Contains("Private"));
    CHECK(!TextOf(result).Contains("Wrong window"));
    const ToolResult wait = CallTool(CreateUiWaitTool(), R"({"app":"com.example.demo","windowId":62,"id":"add"})",
        &fake.Settings(), nullptr);
    REQUIRE(!wait.IsError());
    CHECK(!TextOf(wait).Contains("Private"));
    CHECK(!TextOf(wait).Contains("Wrong window"));
}

TEST_CASE(UiWaitDoesNotInferAbsenceFromInvalidLayout) {
    FakeDeveco fake("UiWaitDoesNotInferAbsenceFromInvalidLayout");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    JsonValue broken = MakeRule("dumpLayout", TreeOutput(R"({"error":"no tree"})"));
    broken.SetInteger("uses", 1);
    rules.Push(broken);
    JsonValue unknown = MakeRule("dumpLayout", TreeOutput(R"({"attributes":{"type":"Text","text":"Unknown"}})"));
    unknown.SetInteger("uses", 1);
    rules.Push(unknown);
    rules.Push(MakeRule("dumpLayout", TreeOutput(emptyTree)));
    fake.SetHdcRules(rules.Serialize().Data());
    const char* args = R"({"app":"com.example.demo","windowId":62,"text":"Add","state":"disappears"})";
    CHECK(CallTool(CreateUiWaitTool(), args, &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiWaitTool(), args, &fake.Settings(), nullptr).IsError());
    CHECK(!CallTool(CreateUiWaitTool(), args, &fake.Settings(), nullptr).IsError());
}

TEST_CASE(UiTreeControls) {
    FakeDeveco fake("UiTreeControls");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule(String("uitest dumpLayout"), TreeOutput(String(sampleTree))));
    fake.SetHdcRules(rules.Serialize().Data());

    const ToolResult result = CallTool(CreateUiTreeTool(), "{}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* controls = data.Find(String("controls"));
    REQUIRE(controls != nullptr);
    REQUIRE(controls->Count() == 2);
    CHECK_TEXT(controls->ItemAt(0).AsText().Data(), "root [515,281][2605,1675] app=com.example.demo window=62");
    CHECK_TEXT(controls->ItemAt(1).AsText().Data(), "  Button \"Add\" id=add [1501,1063][1619,1139] clickable");
    CHECK_INTEGER(data.GetInteger(String("controlCount"), -1), 2);
    CHECK(data.Find(String("truncated")) == nullptr);

    const ToolResult allResult = CallTool(CreateUiTreeTool(), "{\"all\":true}", &fake.Settings(), nullptr);
    CHECK(!allResult.IsError());
    const JsonValue allData = DataOf(allResult);
    const JsonValue* allControls = allData.Find(String("controls"));
    REQUIRE(allControls != nullptr);
    REQUIRE(allControls->Count() == 3);
    CHECK(allControls->ItemAt(2).AsText().StartsWith(String("    ")));

    const ToolResult limitResult = CallTool(CreateUiTreeTool(), "{\"limit\":1}", &fake.Settings(), nullptr);
    CHECK(!limitResult.IsError());
    const JsonValue limitData = DataOf(limitResult);
    CHECK(limitData.GetBoolean(String("truncated"), false));
    CHECK_INTEGER(limitData.GetInteger(String("controlCount"), -1), 2);
    const JsonValue* limitControls = limitData.Find(String("controls"));
    REQUIRE(limitControls != nullptr);
    CHECK_INTEGER(limitControls->Count(), 1);
}

TEST_CASE(UiTreeRetriesOnlyEmptyFirstLayout) {
    FakeDeveco fake("UiTreeRetriesOnlyEmptyFirstLayout");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    JsonValue empty = MakeRule("uitest dumpLayout", TreeOutput(emptyTree));
    empty.SetInteger("uses", 1);
    rules.Push(Move(empty));
    rules.Push(MakeRule("uitest dumpLayout", TreeOutput(sampleTree)));
    fake.SetHdcRules(rules.Serialize().Data());
    const ToolResult result = CallTool(CreateUiTreeTool(), "{}", &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    CHECK_INTEGER(DataOf(result).GetInteger("controlCount"), 2);
    CHECK_INTEGER(CountTreeCalls(fake), 2);
}

TEST_CASE(UiTreeDoesNotRetryBrokenExport) {
    FakeDeveco fake("UiTreeDoesNotRetryBrokenExport");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule("uitest dumpLayout", TreeOutput("broken")));
    fake.SetHdcRules(rules.Serialize().Data());
    CHECK(CallTool(CreateUiTreeTool(), "{}", &fake.Settings(), nullptr).IsError());
    CHECK_INTEGER(CountTreeCalls(fake), 1);
}

TEST_CASE(UiTreeEmpty) {
    FakeDeveco fake("UiTreeEmpty");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule(String("uitest dumpLayout"), TreeOutput(String(emptyTree))));
    fake.SetHdcRules(rules.Serialize().Data());

    const ToolResult appResult = CallTool(CreateUiTreeTool(), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(appResult.IsError());
    CHECK(TextOf(appResult).StartsWith(String("This window is not on the screen")));

    const ToolResult plainResult = CallTool(CreateUiTreeTool(), "{}", &fake.Settings(), nullptr);
    CHECK(plainResult.IsError());
    CHECK(TextOf(plainResult).StartsWith(String("The device shows no controls.")));
    CHECK(TextOf(plainResult).Contains("first-launch dialog"));
    CHECK_INTEGER(CountTreeCalls(fake), 6);

    const ToolResult waitResult = CallTool(
        CreateUiWaitTool(), "{\"id\":\"add\",\"app\":\"com.example.demo\",\"timeoutSeconds\":1}", &fake.Settings(), nullptr);
    CHECK(waitResult.IsError());
    CHECK(TextOf(waitResult).StartsWith(String("The control did not appear within 1 second. This window is not on the screen")));
}

TEST_CASE(UiTreeDistinguishesHiddenRawFocus) {
    FakeDeveco fake("UiTreeDistinguishesHiddenRawFocus");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule("hidumper", String(windowOutput).Replace("0 110 0", "0 -1 0")));
    fake.SetHdcRules(rules.Serialize().Data());
    const JsonValue data = DataOf(CallTool(CreateUiTreeTool(), R"({"view":"windows","windowId":62,"all":true})",
        &fake.Settings(), nullptr));
    REQUIRE(data.Find("windows") && data.Find("windows")->Count() == 1);
    const JsonValue& row = data.Find("windows")->ItemAt(0);
    CHECK(row.GetBoolean("rawFocused", false));
    CHECK(!row.GetBoolean("focused", true));
}

TEST_CASE(UiTreeWindows) {
    FakeDeveco fake("UiTreeWindows");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule(String("hidumper -s WindowManagerService"), String(windowOutput)));
    fake.SetHdcRules(rules.Serialize().Data());

    const ToolResult result = CallTool(CreateUiTreeTool(), "{\"view\":\"windows\"}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* windows = data.Find(String("windows"));
    REQUIRE(windows != nullptr);
    REQUIRE(windows->Count() == 1);
    const JsonValue first = windows->ItemAt(0);
    CHECK_TEXT(MemberText(first, "app").Data(), "com.example.demo");
    CHECK(first.GetBoolean(String("focused"), false));
    const JsonValue* area = first.Find(String("area"));
    REQUIRE(area != nullptr);
    CHECK_INTEGER(area->ItemAt(2).AsInteger(0), 30);

    const ToolResult allResult = CallTool(CreateUiTreeTool(), "{\"view\":\"windows\",\"all\":true}", &fake.Settings(), nullptr);
    CHECK(!allResult.IsError());
    const JsonValue allData = DataOf(allResult);
    const JsonValue* allWindows = allData.Find(String("windows"));
    REQUIRE(allWindows != nullptr);
    CHECK_INTEGER(allWindows->Count(), 2);
}

TEST_CASE(UiTreeWindowFiltersApplyTogetherEvenWithAll) {
    FakeDeveco fake("UiTreeWindowFiltersApplyTogetherEvenWithAll");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule("hidumper", windowOutput));
    fake.SetHdcRules(rules.Serialize().Data());

    const JsonValue byApp = DataOf(CallTool(CreateUiTreeTool(),
        R"({"view":"windows","app":"com.example.demo","all":true})", &fake.Settings(), nullptr));
    REQUIRE(byApp.Find("windows") && byApp.Find("windows")->Count() == 1);
    CHECK_INTEGER(byApp.Find("windows")->ItemAt(0).GetInteger("windowId"), 62);
    const JsonValue byId = DataOf(CallTool(CreateUiTreeTool(),
        R"({"view":"windows","windowId":7})", &fake.Settings(), nullptr));
    REQUIRE(byId.Find("windows") && byId.Find("windows")->Count() == 1);
    CHECK_TEXT(byId.Find("windows")->ItemAt(0).GetText("app").Data(), "com.ohos.sceneboard");
    const JsonValue conflict = DataOf(CallTool(CreateUiTreeTool(),
        R"({"view":"windows","windowId":7,"app":"com.example.demo","all":true})", &fake.Settings(), nullptr));
    REQUIRE(conflict.Find("windows") && conflict.Find("windows")->Count() == 0);
    const JsonValue absent = DataOf(CallTool(CreateUiTreeTool(),
        R"({"view":"windows","app":"com.example.other"})", &fake.Settings(), nullptr));
    REQUIRE(absent.Find("windows") && absent.Find("windows")->Count() == 0);
}

TEST_CASE(UiScreenshotNeverReturnsRawCaptureErrors) {
    FakeDeveco fake("UiScreenshotNeverReturnsRawCaptureErrors");
    REQUIRE(fake.IsReady());
    const String path = JoinPath(fake.Settings().projectRoots[0], "unwritten.png");
    JsonValue args = JsonValue::NewObject();
    args.SetText("saveTo", path);
    args.SetText("app", "com.example.demo");
    const String raw = String("private-device-data\n") + pictureData;
    const String outputs[] = {
        PictureOutput(), PictureOutput(), String("[Fail] ") + raw, raw,
        raw + "\nharmonyMcpFile\n", String("error\nharmonyMcpFile\n") + raw,
        String("unsuccessful\nharmonyMcpFile\n") + pictureData,
        String("success: snapshot display 0 harmonyMcpFile\n") + pictureData
    };
    for (size_t i = 0; i < sizeof(outputs) / sizeof(outputs[0]); ++i) {
        JsonValue rules = JsonValue::NewArray();
        rules.Push(MakeDeviceRule());
        rules.Push(MakeRule("hidumper", windowOutput));
        JsonValue snapshot = MakeRule("snapshot_display", outputs[i]);
        if (i < 2) {
            snapshot.SetInteger("exitCode", 1);
        }
        if (i == 1) {
            snapshot.SetText("errorOutput", raw);
        }
        rules.Push(snapshot);
        fake.SetHdcRules(rules.Serialize().Data());
        const ToolResult result = CallTool(CreateUiScreenshotTool(), args.Serialize().Data(), &fake.Settings(), nullptr);
        CHECK(result.IsError());
        const String response = result.ToJson().Serialize();
        CHECK(!response.Contains("private-device-data"));
        CHECK(!response.Contains("iVBORw0KGgo"));
        CHECK(!response.Contains("harmonyMcpFile"));
        CHECK(!FileExists(path));
    }
    CHECK(fake.HdcCalls().Serialize().Contains("snapshot_display"));
}

TEST_CASE(UiScreenshotRejectsWindowThatDisappearsDuringCapture) {
    CHECK(CreateUiScreenshotTool()->Describe().destructive);
    FakeDeveco fake("UiScreenshotRejectsWindowThatDisappearsDuringCapture");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    JsonValue visible = MakeRule("hidumper", windowOutput);
    visible.SetInteger("uses", 1);
    rules.Push(visible);
    rules.Push(MakeRule("hidumper", String(windowOutput).Replace("0 110 0", "0 -1 0")));
    rules.Push(MakeRule("snapshot_display", PictureOutput()));
    fake.SetHdcRules(rules.Serialize().Data());

    const String path = JoinPath(fake.Settings().projectRoots[0], "existing.png");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(ParentOf(path), error));
    REQUIRE(WriteWholeFile(path, "original", error));
    JsonValue args = JsonValue::NewObject();
    args.SetText("saveTo", path);
    args.SetBoolean("overwrite", true);
    args.SetText("app", "com.example.demo");
    const ToolResult result = CallTool(CreateUiScreenshotTool(), args.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(fake.HdcCalls().Serialize().Contains("snapshot_display"));
    String contents;
    REQUIRE(ReadWholeFile(path, 128, contents, error));
    CHECK_TEXT(contents.Data(), "original");
}

TEST_CASE(UiScreenshotTool) {
    FakeDeveco fake("UiScreenshotTool");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule(String("hidumper -s WindowManagerService"), String(windowOutput)));
    rules.Push(MakeRule(String("snapshot_display"), PictureOutput()));
    fake.SetHdcRules(rules.Serialize().Data());

    const ToolResult screenResult = CallTool(CreateUiScreenshotTool(), "{}", &fake.Settings(), nullptr);
    CHECK(!screenResult.IsError());
    const JsonValue screenData = DataOf(screenResult);
    CHECK_INTEGER(screenData.GetInteger(String("width"), -1), 40);
    CHECK_TEXT(screenResult.Content().ItemAt(1).GetText(String("mimeType")).Data(), "image/jpeg");

    const ToolResult appResult = CallTool(CreateUiScreenshotTool(), "{\"app\":\"com.example.demo\"}", &fake.Settings(), nullptr);
    CHECK(!appResult.IsError());
    const JsonValue appData = DataOf(appResult);
    const JsonValue* area = appData.Find(String("area"));
    REQUIRE(area != nullptr);
    CHECK_TEXT(area->Serialize().Data(), "[10,5,30,15]");
    CHECK_INTEGER(appData.GetInteger(String("width"), -1), 20);

    const ToolResult smallResult = CallTool(CreateUiScreenshotTool(), "{\"longestSide\":100}", &fake.Settings(), nullptr);
    CHECK(!smallResult.IsError());
    CHECK_INTEGER(DataOf(smallResult).GetInteger(String("width"), -1), 40);

    const ToolResult bothResult = CallTool(CreateUiScreenshotTool(), "{\"app\":\"com.example.demo\",\"windowId\":62}", &fake.Settings(), nullptr);
    CHECK(bothResult.IsError());
    CHECK_TEXT(TextOf(bothResult).Data(), "Use only one of app, windowId and area.");

    const ToolResult badAreaResult = CallTool(CreateUiScreenshotTool(), "{\"area\":[5,5,5,9]}", &fake.Settings(), nullptr);
    CHECK(badAreaResult.IsError());

    const String shotPath = JoinPath(fake.Settings().projectRoots[0], String("shots\\a.png"));
    uint32_t removeError = 0;
    (void)RemoveFile(shotPath, removeError);
    JsonValue saveArguments = JsonValue::NewObject();
    saveArguments.SetText(String("saveTo"), shotPath);
    const ToolResult saveResult = CallTool(CreateUiScreenshotTool(), saveArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(!saveResult.IsError());
    CHECK(FileExists(shotPath));
    String savedBytes;
    uint32_t readError = 0;
    if (ReadWholeFile(shotPath, 16 * 1024 * 1024, savedBytes, readError)) {
        CHECK(savedBytes.Length() > 0);
        if (savedBytes.Length() > 0) {
            CHECK_INTEGER(static_cast<unsigned char>(savedBytes[0]), 0x89);
        }
    }
    CHECK_TEXT(saveResult.Content().ItemAt(1).GetText(String("mimeType")).Data(), "image/png");

    const ToolResult againResult = CallTool(CreateUiScreenshotTool(), saveArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(againResult.IsError());
    CHECK(TextOf(againResult).StartsWith(String("The file exists already")));

    JsonValue textArguments = JsonValue::NewObject();
    textArguments.SetText(String("saveTo"), JoinPath(fake.Settings().projectRoots[0], String("shots\\a.txt")));
    const ToolResult textResult = CallTool(CreateUiScreenshotTool(), textArguments.Serialize().Data(), &fake.Settings(), nullptr);
    CHECK(textResult.IsError());
    CHECK_TEXT(TextOf(textResult).Data(), "The extension of saveTo does not fit the format.");
}

TEST_CASE(UiWaitTool) {
    FakeDeveco fake("UiWaitTool");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    rules.Push(MakeRule(String("uitest dumpLayout"), TreeOutput(String(sampleTree))));
    fake.SetHdcRules(rules.Serialize().Data());

    const ToolResult idResult = CallTool(CreateUiWaitTool(), "{\"id\":\"add\"}", &fake.Settings(), nullptr);
    CHECK(!idResult.IsError());
    const JsonValue idData = DataOf(idResult);
    const JsonValue* controls = idData.Find(String("controls"));
    REQUIRE(controls != nullptr);
    CHECK_INTEGER(controls->Count(), 1);

    const ToolResult textResult = CallTool(CreateUiWaitTool(), "{\"text\":\"Missing\",\"timeoutSeconds\":1}", &fake.Settings(), nullptr);
    CHECK(textResult.IsError());
    CHECK_TEXT(TextOf(textResult).Data(), "The control did not appear within 1 second.");

    const ToolResult disappearResult = CallTool(CreateUiWaitTool(), "{\"text\":\"Missing\",\"state\":\"disappears\"}", &fake.Settings(), nullptr);
    CHECK(!disappearResult.IsError());
    CHECK_TEXT(DataOf(disappearResult).GetText(String("state")).Data(), "disappears");

    const ToolResult noSelectorResult = CallTool(CreateUiWaitTool(), "{}", &fake.Settings(), nullptr);
    CHECK(noSelectorResult.IsError());
    CHECK_TEXT(TextOf(noSelectorResult).Data(), "Give at least one of text, contains, id and type.");
}

TEST_CASE(UiWaitReleasesTurn) {
    FakeDeveco fake("UiWaitReleasesTurn");
    REQUIRE(fake.IsReady());
    // The lock is shared by all processes, so the test uses a device of its own.
    const String deviceSerial = MakeUniqueName();
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeNamedDeviceRule(deviceSerial));
    rules.Push(MakeRule(String("uitest dumpLayout"), TreeOutput(String(sampleTree))));
    fake.SetHdcRules(rules.Serialize().Data());

    Event cancellation;
    WaitCall call;
    call.configuration = &fake.Settings();
    call.cancellation = &cancellation;
    call.argumentsText = "{\"text\":\"Missing\",\"timeoutSeconds\":50}";
    Thread thread;
    REQUIRE(thread.Start(RunWaitCall, &call));
    for (int i = 0; i < 200 && CountTreeCalls(fake) == 0; ++i) {
        Sleep(50);
    }
    CHECK(CountTreeCalls(fake) > 0);
    // The call still waits for its control, but others get their turn between two looks.
    SystemLock turn(UiTreeLockName(deviceSerial));
    CHECK(turn.Lock(10000, nullptr) == LockOutcome::Locked);
    CHECK(!thread.Wait(0));
    cancellation.Signal();
    CHECK(thread.Wait(10000));
    thread.Join();
    CHECK(call.result.IsError());
    CHECK_TEXT(TextOf(call.result).Data(), "The operation was cancelled.");
}

TEST_CASE(UiWaitBoundsSlowExport) {
    FakeDeveco fake("UiWaitBoundsSlowExport");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    JsonValue exportRule = MakeRule("uitest dumpLayout", TreeOutput(sampleTree));
    exportRule.SetInteger("delayMilliseconds", 6000);
    rules.Push(Move(exportRule));
    fake.SetHdcRules(rules.Serialize().Data());
    const uint64_t start = GetTickCount64();
    const ToolResult result = CallTool(CreateUiWaitTool(), R"json({"id":"add","timeoutSeconds":1})json", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(!TextOf(result).Contains("within 0 seconds"));
    CHECK(GetTickCount64() - start < 4500);
}

TEST_CASE(UiWaitKeepsTimeout) {
    FakeDeveco fake("UiWaitKeepsTimeout");
    REQUIRE(fake.IsReady());
    // The lock is shared by all processes, so the test uses a device of its own.
    const String deviceSerial = MakeUniqueName();
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeNamedDeviceRule(deviceSerial));
    fake.SetHdcRules(rules.Serialize().Data());
    SystemLock turn(UiTreeLockName(deviceSerial));
    REQUIRE(turn.Lock(10000, nullptr) == LockOutcome::Locked);

    WaitCall call;
    call.configuration = &fake.Settings();
    call.argumentsText = "{\"id\":\"add\",\"timeoutSeconds\":1}";
    Thread thread;
    REQUIRE(thread.Start(RunWaitCall, &call));
    CHECK(thread.Wait(15000));
    thread.Join();
    CHECK(call.result.IsError());
    CHECK_TEXT(TextOf(call.result).Data(),
        "The control tree could not be read within 1 second. The device is busy with another control tree export. Try again.");
    CHECK_INTEGER(CountTreeCalls(fake), 0);
}

TEST_CASE(UiWaitAfterLeftoverExport) {
    FakeDeveco fake("UiWaitAfterLeftoverExport");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeDeviceRule());
    JsonValue busyRule = MakeRule(String("uitest dumpLayout"), String("harmonyMcpBusy\n"));
    busyRule.SetInteger(String("uses"), 1);
    rules.Push(busyRule);
    rules.Push(MakeRule(String("uitest dumpLayout"), TreeOutput(String(sampleTree))));
    fake.SetHdcRules(rules.Serialize().Data());

    const ToolResult result = CallTool(CreateUiWaitTool(), "{\"id\":\"add\"}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    CHECK_INTEGER(CountTreeCalls(fake), 2);
}

}  // namespace HarmonyMcp
