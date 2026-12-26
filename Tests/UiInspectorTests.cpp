#include "TestFramework.h"

#include "Adapters/UiInspector.h"
#include "Core/SystemLock.h"
#include "FakeDeveco.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const serial = "127.0.0.1:5555";

const char* const sampleTree =
    "{\"attributes\":{\"bounds\":\"[0,0][3120,2080]\",\"type\":\"\",\"text\":\"\"},\"children\":[{\"attributes\":{\"bounds\":\"[515,281][2605,1675]\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\",\"type\":\"root\",\"enabled\":\"true\"},\"children\":[{\"attributes\":{\"bounds\":\"[1423,886][1698,957]\",\"type\":\"Text\",\"id\":\"title\",\"text\":\"Bob's App\",\"enabled\":\"true\"},\"children\":[]},{\"attributes\":{\"bounds\":\"[1501,1063][1619,1139]\",\"type\":\"Button\",\"id\":\"add\",\"text\":\"Add\",\"clickable\":\"true\",\"enabled\":\"false\"},\"children\":[]},{\"attributes\":{\"bounds\":\"[10,10][10,10]\",\"type\":\"Text\",\"text\":\"Add\"},\"children\":[]}]}]}";

const char* const samplePngBase64 =
    "iVBORw0KGgoAAAANSUhEUgAAACgAAAAUCAIAAABwJOjsAAAAJ0lEQVR42mP4z8BANqJA63+GUYtHLR61eNTiUYtHLR61eNTikWMxAGDtHQ7V1k7XAAAAAElFTkSuQmCC";

// Rule texts carry JSON: a line end is \\n and a tab is \\t so the JSON sees \n and \t.
const char* const windowList =
    "WindowName           DisplayId Pid     WinId Type Mode Flag ZOrd Orientation [ x    y    w    h    ] [ OffsetX OffsetY ] [ ScaleX  ScaleY  PivotX  PivotY  ]\n"
    "SCBDesktop4          0         1937    7     2001 1    0    2    0           [ 0    0    3120 2080 ] [ 0       0       ] [ 1       1       0.5     0.5     ]\n"
    "livenative0          0         4119    64    1    102  0    110  0           [ 515  281  2090 1394 ] [ 0       0       ] [ 1       1       0.5000960.499857]\n"
    "---------------------------------------------------------------------------------------\n"
    "SCBDialogView10      0         1937    13    2116 1    0    -1   0           [ 1180 381  759  1318 ] [ 0       0       ] [ 1       1       0       0       ]\n"
    "Focus window: 64";

const char* const processList =
    "   PID NAME\n"
    "  1937 com.ohos.sceneboard:extra\n"
    "  4119 com.example.demo\n";

JsonValue MakeRule(const char* match, const String& output) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), output);
    return rule;
}

String MakeHdcRules(const JsonValue& rule) {
    JsonValue rules = JsonValue::NewArray();
    rules.Push(rule);
    return rules.Serialize();
}

String FindCallLine(const JsonValue& calls, const char* containedText) {
    for (size_t i = 0; i < calls.Count(); ++i) {
        const String line = calls.ItemAt(i).GetText(String("line"));
        if (line.Contains(String(containedText))) {
            return line;
        }
    }
    return String();
}

struct TreeReading {
    const Configuration* configuration = nullptr;
    const Event* cancellation = nullptr;
    String deviceSerial;
    uint32_t turnMilliseconds = 30000;
    Array<UiNode> nodes;
    String problem;
    bool succeeded = false;
    bool busy = false;
};

void RunTreeReading(void* rawReading) {
    TreeReading* reading = static_cast<TreeReading*>(rawReading);
    const HdcClient client(*reading->configuration, reading->cancellation);
    const UiInspector inspector(client, reading->deviceSerial);
    reading->succeeded = inspector.ReadTreeWithin(String(), 0, reading->turnMilliseconds, reading->nodes, reading->problem, reading->busy);
}

}  // namespace

TEST_CASE(UiTreeParse) {
    Array<UiNode> nodes;
    String problem;
    REQUIRE(ParseUiTree(String(sampleTree), nodes, problem));
    CHECK(problem.IsEmpty());
    REQUIRE(nodes.Count() == 4);
    CHECK_TEXT(nodes[0].type.Data(), "root");
    CHECK_INTEGER(nodes[0].depth, 0u);
    CHECK_INTEGER(nodes[0].windowId, 62LL);
    CHECK_TEXT(nodes[0].bundleName.Data(), "com.example.demo");
    CHECK_INTEGER(nodes[0].area.left, 515LL);
    CHECK_INTEGER(nodes[0].area.top, 281LL);
    CHECK_INTEGER(nodes[0].area.right, 2605LL);
    CHECK_INTEGER(nodes[0].area.bottom, 1675LL);
    CHECK(nodes[0].enabled);
    CHECK_TEXT(nodes[1].type.Data(), "Text");
    CHECK_TEXT(nodes[1].identifier.Data(), "title");
    CHECK_TEXT(nodes[1].text.Data(), "Bob's App");
    CHECK_TEXT(nodes[2].type.Data(), "Button");
    CHECK_TEXT(nodes[2].bundleName.Data(), "com.example.demo");
    CHECK_INTEGER(nodes[2].depth, 1u);
    CHECK_INTEGER(nodes[2].area.right, 1619LL);
    CHECK(nodes[2].clickable);
    CHECK(!nodes[2].enabled);
    CHECK(!nodes[2].longClickable);
    CHECK_INTEGER(nodes[3].area.left, 10LL);
}

TEST_CASE(UiTreeBroken) {
    Array<UiNode> nodes;
    String problem;
    CHECK(!ParseUiTree(String("{"), nodes, problem));
    CHECK(problem.StartsWith(String("The control tree of the device could not be read")));
    CHECK(nodes.IsEmpty());
    CHECK(ParseUiTree(String("{\"attributes\":{\"type\":\"\"},\"children\":[]}"), nodes, problem));
    CHECK_INTEGER(nodes.Count(), 0u);
    CHECK(problem.IsEmpty());
}

TEST_CASE(UiTreeRejectsMalformedBranchesAndKeepsEmptyLayouts) {
    Array<UiNode> nodes;
    String problem;
    const char* invalid[] = {
        "{}", R"({"error": "failed"})", "[null]", R"({"attributes":"invalid"})",
        R"({"attributes":{"type":"root"},"children":{}})",
        R"({"attributes":{"type":"root"},"children":[{}]})",
        R"([{"attributes":{"type":"Text"}},{"attributes":{"type":"Button","bounds":"bad"}}])"
    };
    for (const char* tree : invalid) {
        CHECK(!ParseUiTree(tree, nodes, problem));
        CHECK(nodes.IsEmpty());
        CHECK(!problem.IsEmpty());
    }
    CHECK(ParseUiTree("[]", nodes, problem));
    CHECK(nodes.IsEmpty());
    CHECK(ParseUiTree(R"({"attributes":{},"children":[]})", nodes, problem));
    CHECK(nodes.IsEmpty());
}

TEST_CASE(UiTreeFind) {
    Array<UiNode> nodes;
    String problem;
    REQUIRE(ParseUiTree(String(sampleTree), nodes, problem));
    UiSelector byText;
    byText.text = String("Add");
    const Array<size_t> textMatches = FindNodes(nodes, byText);
    REQUIRE(textMatches.Count() == 1);
    CHECK_INTEGER(textMatches[0], 2u);

    UiSelector byContained;
    byContained.containedText = String("bob");
    const Array<size_t> containedMatches = FindNodes(nodes, byContained);
    REQUIRE(containedMatches.Count() == 1);
    CHECK_INTEGER(containedMatches[0], 1u);

    UiSelector byIdentifierAndType;
    byIdentifierAndType.identifier = String("add");
    byIdentifierAndType.type = String("button");
    CHECK_INTEGER(FindNodes(nodes, byIdentifierAndType).Count(), 1u);

    UiSelector wrongType;
    wrongType.identifier = String("add");
    wrongType.type = String("Text");
    CHECK_INTEGER(FindNodes(nodes, wrongType).Count(), 0u);

    UiSelector empty;
    CHECK(!HasCondition(empty));
    CHECK_INTEGER(FindNodes(nodes, empty).Count(), 0u);
}

TEST_CASE(UiNodeText) {
    Array<UiNode> nodes;
    String problem;
    REQUIRE(ParseUiTree(String(sampleTree), nodes, problem));
    REQUIRE(nodes.Count() == 4);
    CHECK_TEXT(DescribeNode(nodes[2]).Data(), "Button \"Add\" id=add [1501,1063][1619,1139] clickable disabled");
}

TEST_CASE(UiWindowParse) {
    const Array<WindowEntry> windows = ParseWindowList(String(windowList), String(processList));
    REQUIRE(windows.Count() == 3);
    CHECK_TEXT(windows[1].name.Data(), "livenative0");
    CHECK_INTEGER(windows[1].windowId, 64LL);
    CHECK_INTEGER(windows[1].layer, 110LL);
    CHECK_INTEGER(windows[1].area.left, 515LL);
    CHECK_INTEGER(windows[1].area.top, 281LL);
    CHECK_INTEGER(windows[1].area.right, 2605LL);
    CHECK_INTEGER(windows[1].area.bottom, 1675LL);
    CHECK(windows[1].focused);
    CHECK_TEXT(windows[1].bundleName.Data(), "com.example.demo");
    CHECK_INTEGER(windows[1].processId, 4119LL);
    CHECK_INTEGER(windows[1].displayId, 0LL);
    CHECK_INTEGER(windows[2].layer, -1LL);
    CHECK_TEXT(windows[2].bundleName.Data(), "com.ohos.sceneboard");
    CHECK(!windows[2].focused);
    CHECK_TEXT(windows[0].name.Data(), "SCBDesktop4");
    CHECK_INTEGER(windows[0].windowId, 7LL);
    CHECK_INTEGER(windows[0].layer, 2LL);
    CHECK_INTEGER(windows[0].area.right, 3120LL);
    CHECK_INTEGER(windows[0].area.bottom, 2080LL);
    CHECK(!windows[1].name.IsEmpty());
}

TEST_CASE(UiWindowStrictParsing) {
    const String table = String("----[ability]----\n----ScreenGroup 0----\n") + windowList +
        "\nAll Focus window:\nDisplayId: 0 WindowId: 64\nSingleHand: X[0] Y[0] scale[1]\n"
        "Total window num: 3\nHighlighted windows: 64\n";
    REQUIRE(ParseWindowList(table, processList, true).Count() == 3);
    CHECK(ParseWindowList(table.Replace("num: 3", "num: 4"), processList, true).IsEmpty());
    bool countMatches = true;
    CHECK_INTEGER(ParseWindowList(table.Replace("num: 3", "num: 4"), processList, true, &countMatches).Count(), 3);
    CHECK(!countMatches);
    CHECK(ParseWindowList(table.Replace("num: 3", "num: 2"), processList, true, &countMatches).IsEmpty());
    CHECK(ParseWindowList(windowList, processList, true).IsEmpty());
    CHECK_INTEGER(ParseWindowList(windowList, processList, true, &countMatches).Count(), 3);
    CHECK(!countMatches);
    CHECK(ParseWindowList(table + "Total window num: 3\n", processList, true, &countMatches).IsEmpty());
    const String valid("other 0 78 64 1 102 0 110 0 [ 1 2 3 4 ]\n");
    const char* const broken[] = {
        "demo 0 77 62 1 102 0 110 0 10 5 20 10 ]\n",
        "demo 0 77 62 [ 10 5 20 10 ]\n",
        "demo 0 bad 62 1 102 0 110 0 [ 10 5 20 10 ]\n",
        "demo 0 77 62 1 102 0 bad 0 [ 10 5 20 10 ]\n",
        "demo 0 77 62 1 102 0 110 0 [ 10 5 20 10\n"
    };
    for (const char* row : broken) {
        CHECK(ParseWindowList(valid + row, processList, true).IsEmpty());
        CHECK(ParseWindowList(valid + row, processList, true, &countMatches).IsEmpty());
        CHECK_INTEGER(ParseWindowList(valid + row, processList).Count(), 1);
    }
}

TEST_CASE(UiStrictWindowsRejectConflictingFocusAndDuplicateIds) {
    const String table = String(windowList) + "\nTotal window num: 3\n";
    bool matches = false;
    CHECK(ParseWindowList(table + "Focus window: 7\n", processList, true, &matches).IsEmpty());
    CHECK(ParseWindowList(table + "DisplayId: 0 WindowId: 7\n", processList, true, &matches).IsEmpty());
    CHECK(ParseWindowList(table.Replace("1937    13", "1937    64"), processList, true, &matches).IsEmpty());
    CHECK(ParseWindowList(table + "DisplayId: 0 WindowId: 64\nDisplayId: 0 WindowId: 7\n",
                          processList, true, &matches).IsEmpty());
    CHECK_INTEGER(ParseWindowList(table + "DisplayId: 0 WindowId: 64\n", processList, true, &matches).Count(), 3);
    CHECK(matches);
}

TEST_CASE(UiWindowQueryRequiresCompleteCommandsAndExactMarkers) {
    FakeDeveco fake("UiWindowQueryRequiresCompleteCommandsAndExactMarkers");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, String(serial));
    const String rows("first 0 78 7 1 102 0 12 0 [ 0 0 40 20 ]\r\n"
                      "harmonyMcpProcesses0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ]\r\n"
                      "Total window num: 2\r\n");
    const String processes("harmonyMcpProcesses\r\n77 com.example.demo\r\n78 com.example.other\r\n");
    const String done("harmonyMcpWindowsDone\r\n");
    const String invalid[] = {
        rows, rows + processes, rows + processes + "harmonyMcpWindowsDone1\n",
        rows + "other harmonyMcpProcesses\r\n77 com.example.demo\r\n" + done,
        rows + processes + processes + done, rows + processes + done + "trailing output\n"
    };
    String problem;
    Array<WindowEntry> windows;
    for (const String& output : invalid) {
        JsonValue rule = MakeRule("hidumper", output);
        rule.SetBoolean("rawWindowOutput", true);
        fake.SetHdcRules(MakeHdcRules(rule).Data());
        CHECK(!inspector.ReadWindowsWithin(windows, problem, 0, true));
        CHECK(windows.IsEmpty());
    }
    JsonValue valid = MakeRule("hidumper", rows + processes + done);
    valid.SetBoolean("rawWindowOutput", true);
    fake.SetHdcRules(MakeHdcRules(valid).Data());
    REQUIRE(inspector.ReadWindowsWithin(windows, problem, 0, true));
    REQUIRE(windows.Count() == 2);
    CHECK_INTEGER(windows[1].windowId, 62);
    CHECK_TEXT(windows[1].bundleName.Data(), "com.example.demo");
    const String line = FindCallLine(fake.HdcCalls(), "hidumper");
    CHECK(line.Contains("WindowManagerService -a -a && echo && echo harmonyMcpProcesses"));
    CHECK(line.Contains("&& ps -A -o PID,NAME && echo && echo harmonyMcpWindowsDone"));
}

TEST_CASE(UiReadTree) {
    FakeDeveco fake("UiReadTree");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, String(serial));

    const String savedOutput = String("DumpLayout saved to:/x\r\nharmonyMcpFile\r\n") + String(sampleTree);
    fake.SetHdcRules(MakeHdcRules(MakeRule("dumpLayout", savedOutput)).Data());
    Array<UiNode> nodes;
    String problem;
    CHECK(inspector.ReadTree(String("com.example.demo"), 62, nodes, problem));
    CHECK(problem.IsEmpty());
    REQUIRE(nodes.Count() == 4);
    const String callLine = FindCallLine(fake.HdcCalls(), "dumpLayout");
    CHECK(callLine.Contains(String("dumpLayout -b 'com.example.demo' -w 62 -p $file")));

    fake.SetHdcRules(MakeHdcRules(MakeRule("dumpLayout", String("failed\nharmonyMcpFile\n"))).Data());
    CHECK(!inspector.ReadTree(String(), 0, nodes, problem));
    CHECK(problem.StartsWith(String("The device could not export its control tree.")));
}

TEST_CASE(UiTypedAttributesPreserveFlagsAndRejectDamagedFields) {
    Array<UiNode> nodes;
    String problem;
    REQUIRE(ParseUiTree(R"({"attributes":{"type":"TextInput","focused":true,"enabled":false}})", nodes, problem));
    REQUIRE(nodes.Count() == 1);
    CHECK(nodes[0].focused);
    CHECK(!nodes[0].enabled);
    CHECK(!ParseUiTree(R"({"attributes":{"type":"Button","id":[]}})", nodes, problem));
    CHECK(!ParseUiTree(R"({"attributes":{"type":"Text","enabled":"broken"}})", nodes, problem));
}

TEST_CASE(UiInspectorDoesNotExposeFailedOutput) {
    FakeDeveco fake("UiInspectorDoesNotExposeFailedOutput");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, serial);
    const String tree = R"({"attributes":{"type":"Text","bundleName":"com.example.other","hostWindowId":"73","text":"private-field"}})";
    const String complete = String("DumpLayout saved to:/x\nharmonyMcpFile\n") + tree;
    JsonValue failed = MakeRule("dumpLayout", complete);
    failed.SetInteger("exitCode", 1);
    JsonValue diagnostic = MakeRule("dumpLayout", "");
    diagnostic.SetInteger("exitCode", 1);
    diagnostic.SetText("errorOutput", tree);
    const JsonValue rules[] = {failed, diagnostic, MakeRule("dumpLayout", tree),
                               MakeRule("dumpLayout", tree + "\nharmonyMcpFile\n")};
    String problem;
    Array<UiNode> nodes;
    for (const JsonValue& rule : rules) {
        fake.SetHdcRules(MakeHdcRules(rule).Data());
        CHECK(!inspector.ReadTree("com.example.demo", 62, nodes, problem));
        CHECK(nodes.IsEmpty());
        CHECK(!problem.IsEmpty());
        CHECK(!problem.Contains("private-field"));
        CHECK(!problem.Contains("com.example.other"));
        CHECK(!problem.Contains("harmonyMcpFile"));
    }

    JsonValue windowsRule = MakeRule("hidumper", "private-window 0 77 73 1 102 0 110 0 [ 0 0 100 100 ]\n"
                                               "harmonyMcpProcesses\n77 com.example.other\n");
    windowsRule.SetInteger("exitCode", 1);
    fake.SetHdcRules(MakeHdcRules(windowsRule).Data());
    Array<WindowEntry> windows;
    CHECK(!inspector.ReadWindows(windows, problem));
    CHECK(windows.IsEmpty());
    CHECK(!problem.IsEmpty());
    CHECK(!problem.Contains("private-window"));
    CHECK(!problem.Contains("com.example.other"));
}

TEST_CASE(UiTreeExportsTakeTurns) {
    FakeDeveco fake("UiTreeExportsTakeTurns");
    REQUIRE(fake.IsReady());
    // Like a real device: an export that overlaps with another one fails.
    JsonValue rule = MakeRule("uitest dumpLayout", String("DumpLayout saved to:/x\r\nharmonyMcpFile\r\n") + String(sampleTree));
    rule.SetInteger(String("delayMilliseconds"), 200);
    rule.SetText(String("alone"), MakeUniqueName());
    rule.SetText(String("busyOutput"), String("DumpLayout failed:Get window nodes failed\r\nharmonyMcpFile\r\n"));
    fake.SetHdcRules(MakeHdcRules(rule).Data());

    const size_t readingCount = 4;
    TreeReading readings[readingCount];
    Thread threads[readingCount];
    const String deviceSerial = MakeUniqueName();
    for (size_t i = 0; i < readingCount; ++i) {
        readings[i].configuration = &fake.Settings();
        readings[i].deviceSerial = deviceSerial;
        CHECK(threads[i].Start(RunTreeReading, &readings[i]));
    }
    for (size_t i = 0; i < readingCount; ++i) {
        threads[i].Join();
        CHECK(readings[i].succeeded);
        CHECK_TEXT(readings[i].problem.Data(), "");
        CHECK_INTEGER(readings[i].nodes.Count(), 4);
    }
    CHECK_INTEGER(fake.HdcCalls().Count(), 4);
}

TEST_CASE(UiTreeTurnPerDevice) {
    FakeDeveco fake("UiTreeTurnPerDevice");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeHdcRules(MakeRule("uitest dumpLayout", String("DumpLayout saved to:/x\r\nharmonyMcpFile\r\n") + String(sampleTree))).Data());
    const String busySerial = MakeUniqueName();
    const String freeSerial = MakeUniqueName();
    SystemLock turn(UiTreeLockName(busySerial));
    REQUIRE(turn.Lock(0, nullptr) == LockOutcome::Locked);

    TreeReading blocked;
    blocked.configuration = &fake.Settings();
    blocked.deviceSerial = busySerial;
    blocked.turnMilliseconds = 100;
    Thread blockedThread;
    REQUIRE(blockedThread.Start(RunTreeReading, &blocked));
    blockedThread.Join();
    CHECK(!blocked.succeeded);
    CHECK(blocked.busy);
    CHECK_TEXT(blocked.problem.Data(), "The device is busy with another control tree export. Try again.");
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);

    TreeReading other;
    other.configuration = &fake.Settings();
    other.deviceSerial = freeSerial;
    other.turnMilliseconds = 0;
    Thread otherThread;
    REQUIRE(otherThread.Start(RunTreeReading, &other));
    otherThread.Join();
    CHECK(other.succeeded);
    CHECK(!other.busy);

    turn.Unlock();
    TreeReading later;
    later.configuration = &fake.Settings();
    later.deviceSerial = busySerial;
    later.turnMilliseconds = 0;
    Thread laterThread;
    REQUIRE(laterThread.Start(RunTreeReading, &later));
    laterThread.Join();
    CHECK(later.succeeded);
}

TEST_CASE(UiTreeTurnCancelled) {
    FakeDeveco fake("UiTreeTurnCancelled");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[]");
    const String deviceSerial = MakeUniqueName();
    SystemLock turn(UiTreeLockName(deviceSerial));
    REQUIRE(turn.Lock(0, nullptr) == LockOutcome::Locked);

    Event cancellation;
    TreeReading reading;
    reading.configuration = &fake.Settings();
    reading.cancellation = &cancellation;
    reading.deviceSerial = deviceSerial;
    Thread thread;
    REQUIRE(thread.Start(RunTreeReading, &reading));
    Sleep(100);
    cancellation.Signal();
    CHECK(thread.Wait(10000));
    thread.Join();
    CHECK(!reading.succeeded);
    CHECK(!reading.busy);
    CHECK_TEXT(reading.problem.Data(), "The operation was cancelled.");
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
}

TEST_CASE(UiTreeLeftoverExport) {
    FakeDeveco fake("UiTreeLeftoverExport");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeHdcRules(MakeRule("uitest dumpLayout", String("harmonyMcpBusy\r\n"))).Data());
    TreeReading reading;
    reading.configuration = &fake.Settings();
    reading.deviceSerial = MakeUniqueName();
    reading.turnMilliseconds = 0;
    RunTreeReading(&reading);
    CHECK(!reading.succeeded);
    CHECK(reading.busy);
    CHECK_TEXT(reading.problem.Data(), "The device is busy with another control tree export. Try again.");
    const String callLine = FindCallLine(fake.HdcCalls(), "dumpLayout");
    CHECK(callLine.Contains(String("while ps -A -o ARGS | grep -q '^uitest dumpLayout'; do if [ $i -ge 0 ]; then echo harmonyMcpBusy; exit; fi;")));
}

TEST_CASE(UiCaptureRejectsHiddenAndCoveredWindowsBeforeSnapshot) {
    FakeDeveco fake("UiCaptureRejectsHiddenAndCoveredWindowsBeforeSnapshot");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, String(serial));
    const String table = String(windowList) + "\nTotal window num: 3\nharmonyMcpProcesses\n" + processList;
    fake.SetHdcRules(MakeHdcRules(MakeRule("hidumper", table)).Data());
    ImageResult image;
    String problem;
    CaptureChoice choice;
    choice.windowId = 13;  // negative layer, valid dimensions
    CHECK(!inspector.Capture(choice, image, problem));
    CHECK_TEXT(problem.Data(), "The window is not shown.");
    choice.windowId = 7;  // visible desktop behind an app
    CHECK(!inspector.Capture(choice, image, problem));
    CHECK(problem.Contains("cover"));
    CHECK(FindCallLine(fake.HdcCalls(), "snapshot_display").IsEmpty());
}

TEST_CASE(UiCaptureRejectsSceneBoardDialogEvenWithFocusedApp) {
    FakeDeveco fake("UiCaptureRejectsSceneBoardDialogEvenWithFocusedApp");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, String(serial));
    const String table("helloharmony0 0 6279 61 1 102 0 110 0 [ 10 5 20 10 ]\n"
                       "ARK_APP_SUBWINDOW_En 0 1985 60 2128 102 0 1000 0 [ 0 0 40 20 ]\n"
                       "Focus window: 61\nTotal window num: 2\nharmonyMcpProcesses\n"
                       "6279 com.example.helloharmony\n1985 com.ohos.sceneboard\n");
    JsonValue rules = JsonValue::NewArray();
    JsonValue initialDialog = MakeRule("hidumper", table);
    initialDialog.SetInteger("uses", 1);
    rules.Push(initialDialog);
    JsonValue passive = MakeRule("hidumper", table.Replace("ARK_APP_SUBWINDOW_En", "SCBCompanionView7"));
    passive.SetInteger("uses", 3);
    rules.Push(passive);
    rules.Push(MakeRule("hidumper", table));
    rules.Push(MakeRule("snapshot_display", String("success\nharmonyMcpFile\n") + samplePngBase64));
    fake.SetHdcRules(rules.Serialize().Data());
    ImageResult image;
    String problem;
    CaptureChoice app;
    app.bundleName = "com.example.helloharmony";
    CHECK(!inspector.Capture(app, image, problem));
    CHECK(problem.Contains("cover"));
    CHECK(image.bytes.IsEmpty());
    CHECK(FindCallLine(fake.HdcCalls(), "snapshot_display").IsEmpty());

    REQUIRE(inspector.Capture(app, image, problem));
    CHECK_INTEGER(image.width, 20);
    CHECK(!inspector.Capture(app, image, problem));
    CHECK(problem.Contains("cover"));
    CHECK(image.bytes.IsEmpty());
}

TEST_CASE(UiCaptureChecksWindowIdentityAroundSnapshot) {
    FakeDeveco fake("UiCaptureChecksWindowIdentityAroundSnapshot");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, String(serial));
    const String table("demo0 0 77 5 1 102 0 110 0 [ 10 5 20 10 ]\n"
                       "SCBGestureBack18 0 78 8 1 102 0 4102 0 [ 0 0 40 20 ]\n"
                       "Focus window: 5\nharmonyMcpProcesses\n77 com.example.demo\n78 com.ohos.sceneboard\n");
    JsonValue rules = JsonValue::NewArray();
    JsonValue first = MakeRule("hidumper", table);
    first.SetInteger("uses", 3);
    rules.Push(first);
    rules.Push(MakeRule("hidumper", table.Replace("77", "79")));
    rules.Push(MakeRule("snapshot_display", String("success\nharmonyMcpFile\n") + samplePngBase64));
    fake.SetHdcRules(rules.Serialize().Data());
    ImageResult image;
    String problem;
    CaptureChoice choice;
    choice.windowId = 5;
    REQUIRE(inspector.Capture(choice, image, problem));
    CHECK_INTEGER(image.width, 20);
    CHECK(!inspector.Capture(choice, image, problem));
    CHECK(problem.Contains("changed"));
    CHECK(image.bytes.IsEmpty());
}

TEST_CASE(UiCaptureRequiresMatchingDisplay) {
    FakeDeveco fake("UiCaptureRequiresMatchingDisplay");
    REQUIRE(fake.IsReady());
    const String table("demo0 1 77 5 1 102 0 110 0 [ 10 5 20 10 ]\nFocus window: 5\n"
                       "Total window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n");
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeRule("hidumper", table));
    const char* headers[] = {"success: snapshot display 0", "success", "success: snapshot display 1"};
    for (const char* header : headers) {
        JsonValue rule = MakeRule("snapshot_display", String(header) + "\nharmonyMcpFile\n" + samplePngBase64);
        rule.SetInteger("uses", 1);
        rules.Push(rule);
    }
    fake.SetHdcRules(rules.Serialize().Data());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, serial);
    CaptureChoice choice;
    choice.windowId = 5;
    String problem;
    ImageResult image;
    CHECK(!inspector.Capture(choice, image, problem));
    CHECK(image.bytes.IsEmpty());
    CHECK(!inspector.Capture(choice, image, problem));
    CHECK(image.bytes.IsEmpty());
    REQUIRE(inspector.Capture(choice, image, problem));
    CHECK_INTEGER(image.width, 20u);
    CHECK(!FindCallLine(fake.HdcCalls(), "snapshot_display -i 1").IsEmpty());
}

TEST_CASE(UiCapture) {
    FakeDeveco fake("UiCapture");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const UiInspector inspector(client, String(serial));

    const String snapshotOutput = String("success: snapshot display 0\r\nharmonyMcpFile\r\n") + String(samplePngBase64);
    const String windowOutput = String("demo0 0 77 5 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\n"
                                       "Total window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n");
    JsonValue rules = JsonValue::NewArray();
    rules.Push(MakeRule("snapshot_display", snapshotOutput));
    rules.Push(MakeRule("hidumper", windowOutput));
    fake.SetHdcRules(rules.Serialize().Data());

    ImageResult wholeResult;
    String problem;
    CaptureChoice wholeChoice;
    CHECK(inspector.Capture(wholeChoice, wholeResult, problem));
    CHECK(problem.IsEmpty());
    CHECK_INTEGER(wholeResult.width, 40u);
    CHECK_INTEGER(wholeResult.height, 20u);

    ImageResult appResult;
    CaptureChoice appChoice;
    appChoice.bundleName = String("com.example.demo");
    CHECK(inspector.Capture(appChoice, appResult, problem));
    CHECK_INTEGER(appResult.area.left, 10);
    CHECK_INTEGER(appResult.area.top, 5);
    CHECK_INTEGER(appResult.area.width, 20);
    CHECK_INTEGER(appResult.area.height, 10);
    CHECK_INTEGER(appResult.width, 20u);

    ImageResult otherResult;
    CaptureChoice otherChoice;
    otherChoice.bundleName = String("com.example.other");
    CHECK(!inspector.Capture(otherChoice, otherResult, problem));
    CHECK_TEXT(problem.Data(), "The app com.example.other has no window on the screen.");

    ImageResult missingResult;
    CaptureChoice missingChoice;
    missingChoice.windowId = 9;
    CHECK(!inspector.Capture(missingChoice, missingResult, problem));
    CHECK_TEXT(problem.Data(), "The window 9 does not exist.");

    fake.SetHdcRules(MakeHdcRules(MakeRule("snapshot_display", String("error: displayId 7 invalid!\nharmonyMcpFile\n"))).Data());
    ImageResult failedResult;
    CaptureChoice failedChoice;
    CHECK(!inspector.Capture(failedChoice, failedResult, problem));
    CHECK_TEXT(problem.Data(), "The device could not take a screenshot.");
}

}  // namespace HarmonyMcp
