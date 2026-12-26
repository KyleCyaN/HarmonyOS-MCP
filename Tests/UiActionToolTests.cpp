#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/UiActionTool.h"

namespace HarmonyMcp {

namespace {

// The device list rule comes first: every call starts with the selected serial.
// The rule text is JSON, so the output text is given in its escaped JSON form.
const char* const demoWindow = R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p";

void SetUiRules(FakeDeveco& fake, const char* uiInputOutput, const char* windowRules = demoWindow) {
    const String rules = String(R"p([{"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},)p")
        + String(windowRules)
        + String(R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"\",\"bounds\":\"[0,0][3120,2080]\"},\"children\":[{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\",\"bounds\":\"[0,0][100,100]\"},\"children\":[{\"attributes\":{\"type\":\"Button\",\"id\":\"add\",\"text\":\"Add\",\"bounds\":\"[10,20][30,40]\"},\"children\":[]},{\"attributes\":{\"type\":\"TextInput\",\"id\":\"input\",\"text\":\"hello\",\"focused\":\"true\",\"bounds\":\"[50,50][90,60]\"},\"children\":[]},{\"attributes\":{\"type\":\"Text\",\"text\":\"Add\",\"bounds\":\"[0,60][20,80]\"},\"children\":[]}]}]}"},)p")
        + String(R"p({"match":"uinput","output":"move to 1 2\nharmonyMcpMouseExit=0\n"},)p")
        + String(R"p({"match":"uiInput","output":")p") + String(uiInputOutput) + String(R"p("}])p");
    fake.SetHdcRules(rules.Data());
}

String EditorRule(const String& text, int64_t uses = 0) {
    JsonValue attributes = JsonValue::NewObject();
    attributes.SetText("type", "TextInput");
    attributes.SetText("id", "input");
    attributes.SetText("text", text);
    attributes.SetText("bundleName", "com.example.demo");
    attributes.SetText("hostWindowId", "62");
    attributes.SetText("focused", "true");
    attributes.SetText("bounds", "[50,50][90,60]");
    JsonValue root = JsonValue::NewObject();
    root.Set("attributes", Move(attributes));
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "dumpLayout");
    rule.SetText("output", String("DumpLayout saved to:/x\nharmonyMcpFile\n") + root.Serialize());
    if (uses > 0) {
        rule.SetInteger("uses", uses);
    }
    return rule.Serialize() + ",";
}

String MemberText(const JsonValue& object, const char* name) {
    const JsonValue* member = object.Find(String(name));
    if (member == nullptr) {
        return String();
    }
    return member->AsText();
}

String FindLineStartingWith(const JsonValue& calls, const char* prefix) {
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).StartsWith(String(prefix))) {
            return CallLine(calls, i);
        }
    }
    return String();
}

}  // namespace

TEST_CASE(UiKeyCodes) {
    CHECK_INTEGER(FindKeyCode(String("ctrl")), 2072);
    CHECK_INTEGER(FindKeyCode(String("A")), 2017);
    CHECK_INTEGER(FindKeyCode(String("z")), 2042);
    CHECK_INTEGER(FindKeyCode(String("0")), 2000);
    CHECK_INTEGER(FindKeyCode(String("F12")), 2101);
    CHECK_INTEGER(FindKeyCode(String("Enter")), 2054);
    CHECK_INTEGER(FindKeyCode(String("F13")), -1);
    CHECK_INTEGER(FindKeyCode(String("")), -1);
    CHECK_INTEGER(FindKeyCode(String("Foo")), -1);
}

TEST_CASE(UiActionClick) {
    FakeDeveco fake("UiActionClick");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"id\":\"add\"}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger(String("x"), -1), 20);
    CHECK_INTEGER(data.GetInteger(String("y"), -1), 30);
    CHECK(data.GetText(String("control")).StartsWith(String("Button \"Add\"")));
    const JsonValue calls = fake.HdcCalls();
    CHECK(CallLine(calls, calls.Count() - 1).EndsWith(String("uitest uiInput click 20 30")));

    const ToolResult pointResult = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"x\":5,\"y\":6}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!pointResult.IsError());
    const JsonValue pointCalls = fake.HdcCalls();
    CHECK_INTEGER(pointCalls.Count(), calls.Count() + 3);
    CHECK(CallLine(pointCalls, pointCalls.Count() - 1).EndsWith(String("click 5 6")));
}

TEST_CASE(UiActionAmbiguous) {
    FakeDeveco fake("UiActionAmbiguous");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult ambiguous = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"text\":\"Add\"}",
        &fake.Settings(),
        nullptr);
    CHECK(ambiguous.IsError());
    const String ambiguousText = TextOf(ambiguous);
    CHECK(ambiguousText.StartsWith(String("2 controls match; choose one with index:")));
    CHECK(ambiguousText.Contains(String("1: Text \"Add\"")));

    const ToolResult chosen = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"text\":\"Add\",\"index\":1}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!chosen.IsError());
    const JsonValue chosenData = DataOf(chosen);
    CHECK_INTEGER(chosenData.GetInteger(String("x"), -1), 10);
    CHECK_INTEGER(chosenData.GetInteger(String("y"), -1), 70);

    const ToolResult tooLarge = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"text\":\"Add\",\"index\":2}",
        &fake.Settings(),
        nullptr);
    CHECK(tooLarge.IsError());
    CHECK_TEXT(TextOf(tooLarge).Data(), "index is too large; 2 controls match.");

    const ToolResult noMatch = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"id\":\"nope\"}",
        &fake.Settings(),
        nullptr);
    CHECK(noMatch.IsError());
    CHECK_TEXT(TextOf(noMatch).Data(), "No control matches. Look at the screen with ui_tree.");
}

TEST_CASE(UiActionCovered) {
    FakeDeveco fake("UiActionCovered");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"p([{"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},{"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"\"},\"children\":[]}"}])p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"id\":\"add\",\"app\":\"com.example.demo\"}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("This window is not on the screen or is covered by a dialog.")));
}

TEST_CASE(UiActionMouse) {
    FakeDeveco fake("UiActionMouse");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult rightResult = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"rightClick\",\"x\":5,\"y\":6}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!rightResult.IsError());
    const JsonValue rightCalls = fake.HdcCalls();
    CHECK(CallLine(rightCalls, rightCalls.Count() - 1).Contains(String("uinput -M -m 5 6 -c 1")));

    const ToolResult scrollResult = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"scroll\",\"x\":5,\"y\":6,\"steps\":-2}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!scrollResult.IsError());
    const JsonValue scrollCalls = fake.HdcCalls();
    CHECK(CallLine(scrollCalls, scrollCalls.Count() - 1).Contains(String("-s -30")));

    const ToolResult hoverResult = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"hover\",\"x\":5,\"y\":6}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!hoverResult.IsError());
    const JsonValue hoverCalls = fake.HdcCalls();
    CHECK(CallLine(hoverCalls, hoverCalls.Count() - 1).Contains(String("-m 5 6")));
}

TEST_CASE(UiActionMouseRejectsPartialExecution) {
    FakeDeveco fake("UiActionMouseRejectsPartialExecution");
    REQUIRE(fake.IsReady());
    const String rules = String(demoWindow)
        + R"p({"match":"uinput","uses":1,"output":"move to 5 6\ninvalid click\nharmonyMcpMouseExit=0\n"},)p"
          R"p({"match":"uinput","uses":1,"output":"move to 5 6\nharmonyMcpMouseExit=1\n"},)p"
          R"p({"match":"uinput","output":"move to 5 6\n"},)p";
    SetUiRules(fake, R"p(No Error\n)p", rules.Data());
    CHECK(CallTool(CreateUiActionTool(), R"({"action":"rightClick","x":5,"y":6})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiActionTool(), R"({"action":"scroll","x":5,"y":6})", &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiActionTool(), R"({"action":"hover","x":5,"y":6})", &fake.Settings(), nullptr).IsError());
    CHECK(fake.HdcCalls().Serialize().Contains("harmonyMcpMouseExit=$status"));
}

TEST_CASE(UiActionRejectsExplicitEmptyScope) {
    FakeDeveco fake("UiActionRejectsExplicitEmptyScope");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const char* denied[] = {
        R"({"action":"text","id":"","inputText":"private","clearFirst":true})",
        R"({"action":"text","contains":"  ","inputText":"private"})",
        R"({"action":"key","app":"","keys":["Delete"]})",
        R"({"action":"click","id":"add","device":""})",
        R"({"action":"click","type":"","id":"add"})"
    };
    for (const char* args : denied) {
        CHECK(CallTool(CreateUiActionTool(), args, &fake.Settings(), nullptr).IsError());
    }
    CHECK_INTEGER(fake.HdcCalls().Count(), 0u);
}

TEST_CASE(UiActionSwipe) {
    FakeDeveco fake("UiActionSwipe");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"swipe\",\"x\":1,\"y\":2,\"toX\":3,\"toY\":4,\"speed\":900}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!result.IsError());
    const JsonValue calls = fake.HdcCalls();
    CHECK(CallLine(calls, calls.Count() - 1).EndsWith(String("swipe 1 2 3 4 900")));

    const ToolResult missingEnd = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"swipe\",\"x\":1,\"y\":2}",
        &fake.Settings(),
        nullptr);
    CHECK(missingEnd.IsError());
    CHECK_TEXT(TextOf(missingEnd).Data(), "The action swipe needs toX and toY.");

    const ToolResult halfEnd = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"swipe\",\"x\":1,\"y\":2,\"toX\":3}",
        &fake.Settings(),
        nullptr);
    CHECK(halfEnd.IsError());
    CHECK_TEXT(TextOf(halfEnd).Data(), "toX and toY belong together.");
}

TEST_CASE(UiActionKey) {
    FakeDeveco fake("UiActionKey");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"key\",\"keys\":[\"Ctrl\",\"A\"]}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!result.IsError());
    const JsonValue calls = fake.HdcCalls();
    CHECK(CallLine(calls, calls.Count() - 1).EndsWith(String("keyEvent 2072 2017")));

    const ToolResult unknown = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"key\",\"keys\":[\"Foo\"]}",
        &fake.Settings(),
        nullptr);
    CHECK(unknown.IsError());
    CHECK_TEXT(TextOf(unknown).Data(), "Unknown key: Foo");

    const ToolResult missing = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"key\"}",
        &fake.Settings(),
        nullptr);
    CHECK(missing.IsError());
    CHECK_TEXT(TextOf(missing).Data(), "The action key needs keys.");
}

TEST_CASE(UiActionScopedKeysAndPoints) {
    FakeDeveco fake("UiActionScopedKeysAndPoints");
    REQUIRE(fake.IsReady());
    CHECK(CreateUiActionTool()->Describe().destructive);
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 63 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nFocus window: 63\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p");
    const char* denied[] = {
        R"json({"action":"key","keys":["Delete"],"app":"com.example.demo","windowId":62})json",
        R"json({"action":"key","keys":["Enter"],"app":"com.example.other"})json",
        R"json({"action":"click","x":15,"y":6,"windowId":62})json",
        R"json({"action":"click","x":30,"y":6,"windowId":63})json",
        R"json({"action":"drag","x":15,"y":6,"toX":20,"toY":15,"app":"com.example.demo"})json"
    };
    for (const char* args : denied) {
        const ToolResult result = CallTool(CreateUiActionTool(), args, &fake.Settings(), nullptr);
        CHECK(result.IsError());
    }
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
    const ToolResult key = CallTool(CreateUiActionTool(),
        R"json({"action":"key","keys":["Enter"],"app":"com.example.demo","windowId":63})json",
        &fake.Settings(), nullptr);
    CHECK(!key.IsError());
    CHECK(fake.HdcCalls().Serialize().Contains("keyEvent 2054"));
    const ToolResult click = CallTool(CreateUiActionTool(),
        R"json({"action":"click","x":10,"y":5,"windowId":63})json", &fake.Settings(), nullptr);
    CHECK(!click.IsError());
    CHECK(fake.HdcCalls().Serialize().Contains("click 10 5"));
}

TEST_CASE(UiActionChecksSelectorAndGestureOcclusion) {
    FakeDeveco fake("UiActionChecksSelectorAndGestureOcclusion");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ]\npopup 0 78 63 1 102 0 130 0 [ 15 25 10 10 ]\nFocus window: 62\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n78 com.example.popup\n"},)p");
    const char* denied[] = {
        R"json({"action":"click","windowId":62,"id":"add"})json",
        R"json({"action":"rightClick","id":"add"})json",
        R"json({"action":"hover","x":20,"y":30,"app":"com.example.demo"})json",
        R"json({"action":"swipe","id":"input","toX":100,"toY":55})json",
        R"json({"action":"drag","windowId":62,"x":5,"y":30,"toX":60,"toY":30})json",
        R"json({"action":"drag","windowId":62,"x":20,"y":70,"toX":20,"toY":5})json"
    };
    for (const char* args : denied) {
        CHECK(CallTool(CreateUiActionTool(), args, &fake.Settings(), nullptr).IsError());
    }
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
    CHECK(!fake.HdcCalls().Serialize().Contains("uinput"));
    // A higher window elsewhere on the same display must not block the gesture.
    CHECK(!CallTool(CreateUiActionTool(), R"json({"action":"drag","windowId":62,"x":5,"y":35,"toX":60,"toY":35})json",
        &fake.Settings(), nullptr).IsError());
}

TEST_CASE(UiActionRejectsWrongFocusAndDisplayBeforeClick) {
    FakeDeveco fake("UiActionRejectsWrongFocusAndDisplayBeforeClick");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ]\nother 0 78 63 1 102 0 130 0 [ 100 100 50 50 ]\nFocus window: 63\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n78 com.example.other\n"},)p"
        R"p({"match":"hidumper","uses":1,"output":"demo0 1 77 62 1 102 0 110 0 [ 0 0 100 100 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ]\npopup 0 78 63 1 102 0 130 0 [ 65 50 15 15 ]\nFocus window: 62\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n78 com.example.popup\n"},)p");
    CHECK(CallTool(CreateUiActionTool(), R"json({"action":"click","id":"add","windowId":62})json",
        &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiActionTool(), R"json({"action":"scroll","id":"add","app":"com.example.demo"})json",
        &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiActionTool(), R"json({"action":"text","id":"input","inputText":"private"})json",
        &fake.Settings(), nullptr).IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
    CHECK(!fake.HdcCalls().Serialize().Contains("uinput"));
}

TEST_CASE(UiActionCanClickTopmostSceneBoardDialog) {
    FakeDeveco fake("UiActionCanClickTopmostSceneBoardDialog");
    REQUIRE(fake.IsReady());
    // On HarmonyOS PC the dialog can cover a focused app without taking keyboard focus.
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ]\nARK_APP_SUBWINDOW_En 0 78 60 2128 102 0 1000 0 [ 0 0 100 100 ]\nSCBGestureBack18 0 78 21 2111 1 0 4102 0 [ 0 0 100 100 ]\nFocus window: 62\nTotal window num: 3\nharmonyMcpProcesses\n77 com.example.demo\n78 com.ohos.sceneboard\n"},)p"
        R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n[{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.ohos.sceneboard\",\"hostWindowId\":\"60\"},\"children\":[{\"attributes\":{\"type\":\"Text\",\"id\":\"label\",\"bounds\":\"[10,20][30,40]\",\"text\":\"Never add\"}}]},{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\"},\"children\":[{\"attributes\":{\"type\":\"Button\",\"id\":\"add\",\"bounds\":\"[10,20][30,40]\"}}]}]"},)p");
    CHECK(CallTool(CreateUiActionTool(), R"json({"action":"click","app":"com.example.demo","id":"add"})json",
        &fake.Settings(), nullptr).IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
    CHECK(!CallTool(CreateUiActionTool(), R"json({"action":"click","app":"com.ohos.sceneboard","text":"Never add"})json",
        &fake.Settings(), nullptr).IsError());
    CHECK(fake.HdcCalls().Serialize().Contains("uiInput click 20 30"));
}

TEST_CASE(UiActionTextPointRequiresEditorAtRequestedPosition) {
    FakeDeveco fake("UiActionTextPointRequiresEditorAtRequestedPosition");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    CHECK(CallTool(CreateUiActionTool(), R"json({"action":"text","x":5,"y":5,"inputText":"private","clearFirst":true})json",
        &fake.Settings(), nullptr).IsError());
    CHECK(CallTool(CreateUiActionTool(), R"json({"action":"text","x":90,"y":55,"inputText":"private"})json",
        &fake.Settings(), nullptr).IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
}

TEST_CASE(UiActionTextPointDoesNotClearOldEditor) {
    FakeDeveco fake("UiActionTextPointDoesNotClearOldEditor");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\"},\"children\":[{\"attributes\":{\"type\":\"TextInput\",\"id\":\"destination\",\"bounds\":\"[5,5][25,25]\"}},{\"attributes\":{\"type\":\"TextInput\",\"id\":\"old\",\"bounds\":\"[50,50][90,60]\",\"focused\":\"true\"}}]}"},)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","x":15,"y":15,"inputText":"private","clearFirst":true})json",
        &fake.Settings(), nullptr);
    CHECK(result.IsError());
    const String calls = fake.HdcCalls().Serialize();
    CHECK(calls.Contains("uiInput click 15 15"));
    CHECK(!calls.Contains("keyEvent"));
    CHECK(!calls.Contains("uiInput text"));
}

TEST_CASE(UiActionCanSelectFocusedSearchChild) {
    FakeDeveco fake("UiActionCanSelectFocusedSearchChild");
    REQUIRE(fake.IsReady());
    // Some IME sessions contribute to the total without a visible window row.
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ]\nFocus window: 62\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\"},\"children\":[{\"attributes\":{\"type\":\"Search\",\"id\":\"board_search\",\"bounds\":\"[0,0][90,50]\",\"focused\":\"true\"},\"children\":[{\"attributes\":{\"type\":\"SearchField\",\"id\":\"__SearchField__board_search\",\"bounds\":\"[10,5][80,45]\",\"text\":\"MCP\"}}]}]}"},)p");
    CHECK(CallTool(CreateUiActionTool(), R"({"action":"text","x":85,"y":25,"inputText":"private","clearFirst":true})",
        &fake.Settings(), nullptr).IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
    const char* requests[] = {
        R"json({"action":"text","id":"__SearchField__board_search","inputText":"MCP","clearFirst":true})json",
        R"json({"action":"text","x":45,"y":25,"inputText":"MCP","clearFirst":true})json"
    };
    for (const char* args : requests) {
        const ToolResult result = CallTool(CreateUiActionTool(), args, &fake.Settings(), nullptr);
        REQUIRE(!result.IsError());
        CHECK_TEXT(DataOf(result).GetText("fieldText").Data(), "MCP");
    }
}

TEST_CASE(UiActionRejectsReplacedSearchChild) {
    FakeDeveco fake("UiActionRejectsReplacedSearchChild");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"dumpLayout","uses":1,"output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\"},\"children\":[{\"attributes\":{\"type\":\"Search\",\"id\":\"board_search\",\"bounds\":\"[0,0][90,50]\"},\"children\":[{\"attributes\":{\"type\":\"SearchField\",\"id\":\"before\",\"bounds\":\"[10,5][80,45]\"}}]}]}"},)p"
        R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\"},\"children\":[{\"attributes\":{\"type\":\"Search\",\"id\":\"board_search\",\"bounds\":\"[0,0][90,50]\",\"focused\":\"true\"},\"children\":[{\"attributes\":{\"type\":\"SearchField\",\"id\":\"after\",\"bounds\":\"[10,5][80,45]\"}}]}]}"},)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","type":"SearchField","inputText":"private","clearFirst":true})json",
        &fake.Settings(), nullptr);
    CHECK(result.IsError());
    const String calls = fake.HdcCalls().Serialize();
    CHECK(calls.Contains("uiInput click"));
    CHECK(!calls.Contains("keyEvent"));
    CHECK(!calls.Contains("uiInput text"));
}

TEST_CASE(UiActionUnknownFocusDoesNotSendKeys) {
    FakeDeveco fake("UiActionUnknownFocusDoesNotSendKeys");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p", "");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"key","keys":["Delete"],"windowId":62})json", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("keyEvent"));
}

TEST_CASE(UiActionReplacedEditorDoesNotClear) {
    FakeDeveco fake("UiActionReplacedEditorDoesNotClear");
    REQUIRE(fake.IsReady());
    // After the click a different field has the same type, position and selector index.
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"dumpLayout","uses":1,"output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"TextInput\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\",\"id\":\"first\",\"bounds\":\"[50,50][90,60]\"}}"},)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","type":"TextInput","index":0,"inputText":"private","clearFirst":true})json",
        &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("Nothing was typed"));
    const String calls = fake.HdcCalls().Serialize();
    CHECK(calls.Contains("uiInput click"));
    CHECK(!calls.Contains("keyEvent"));
    CHECK(!calls.Contains("uiInput text"));
}

TEST_CASE(UiActionSameIdInNewWindowDoesNotClear) {
    FakeDeveco fake("UiActionSameIdInNewWindowDoesNotClear");
    REQUIRE(fake.IsReady());
    // WindowManager still reports 62, but the second accessibility tree is already for window 63.
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"dumpLayout","uses":1,"output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"TextInput\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\",\"id\":\"input\",\"bounds\":\"[50,50][90,60]\"}}"},)p"
        R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"TextInput\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"63\",\"id\":\"input\",\"bounds\":\"[50,50][90,60]\",\"focused\":\"true\"}}"},)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","id":"input","inputText":"private","clearFirst":true})json", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("Nothing was typed"));
    const String calls = fake.HdcCalls().Serialize();
    CHECK(calls.Contains("uiInput click"));
    CHECK(!calls.Contains("keyEvent"));
    CHECK(!calls.Contains("uiInput text"));
}

TEST_CASE(UiActionCannotClearNonEditor) {
    FakeDeveco fake("UiActionCannotClearNonEditor");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","id":"add","inputText":"private","clearFirst":true})json", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
}

TEST_CASE(UiActionChangedWindowAfterTyping) {
    FakeDeveco fake("UiActionChangedWindowAfterTyping");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"hidumper","output":"demo0 0 77 63 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 63\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","windowId":62,"inputText":"hello"})json", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("The typed text may be incomplete"));
}

TEST_CASE(UiActionText) {
    FakeDeveco fake("UiActionText");
    REQUIRE(fake.IsReady());
    const String rules = String(demoWindow) + EditorRule("hello", 3) + EditorRule("it's\xE3\x80\x82", 1)
        + EditorRule("it's", 2) + EditorRule("it'shello");
    SetUiRules(fake, R"p(No Error\n)p", rules.Data());
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"id\":\"input\",\"inputText\":\"it's\",\"clearFirst\":true}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(MemberText(data, "fieldText").Data(), "it's");
    CHECK(!FindLineStartingWith(fake.HdcCalls(), "-t 127.0.0.1:5555 shell uitest uiInput click 70 55").IsEmpty());
    const String textLine = FindLineStartingWith(fake.HdcCalls(), "-t 127.0.0.1:5555 shell eval");
    REQUIRE(!textLine.IsEmpty());
    CHECK(!textLine.Contains(String("click")));
    CHECK(!textLine.Contains("keyEvent"));
    const String calls = fake.HdcCalls().Serialize();
    const size_t select = calls.IndexOf("keyEvent 2072 2017");
    const size_t typed = calls.IndexOf("uiInput text");
    const size_t backspace = calls.IndexOf("keyEvent 2055");
    REQUIRE(select < typed && typed < backspace && backspace != String::notFound);
    CHECK(calls.IndexOf("dumpLayout", select) < typed);
    CHECK(calls.IndexOf("dumpLayout", typed) < backspace);

    const ToolResult withoutTarget = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"inputText\":\"hello\"}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!withoutTarget.IsError());
    const JsonValue withoutTargetData = DataOf(withoutTarget);
    CHECK(withoutTargetData.Find(String("x")) == nullptr);
}

TEST_CASE(UiActionTextChecksEveryStepAndReadback) {
    FakeDeveco fake("UiActionTextChecksEveryStepAndReadback");
    REQUIRE(fake.IsReady());
    const char* args = R"({"action":"text","inputText":"full","clearFirst":true})";
    const String failedSelect = String(demoWindow)
        + R"p({"match":"keyEvent 2072","output":"selection failed\n"},)p";
    SetUiRules(fake, R"p(No Error\n)p", failedSelect.Data());
    CHECK(CallTool(CreateUiActionTool(), args, &fake.Settings(), nullptr).IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput text"));
    CHECK(!fake.HdcCalls().Serialize().Contains("keyEvent 2055"));

    FakeDeveco unchanged("UiActionTextUnchanged");
    REQUIRE(unchanged.IsReady());
    SetUiRules(unchanged, R"p(No Error\n)p");
    CHECK(CallTool(CreateUiActionTool(), args, &unchanged.Settings(), nullptr).IsError());
    CHECK(!unchanged.HdcCalls().Serialize().Contains("keyEvent 2055"));

    FakeDeveco capped("UiActionTextCapped");
    REQUIRE(capped.IsReady());
    const String clipped = String(demoWindow) + EditorRule("old", 2) + EditorRule("full");
    SetUiRules(capped, R"p(No Error\n)p", clipped.Data());
    const ToolResult success = CallTool(CreateUiActionTool(), args, &capped.Settings(), nullptr);
    REQUIRE(!success.IsError());
    CHECK_TEXT(DataOf(success).GetText("fieldText").Data(), "full");
    CHECK(!capped.HdcCalls().Serialize().Contains("keyEvent 2055"));
}

TEST_CASE(UiActionChecksMarkedInsertionAndRetry) {
    FakeDeveco fake("UiMarkedInsert");
    REQUIRE(fake.IsReady());
    const String rules = String(demoWindow) + EditorRule("left-right", 1) +
        EditorRule("left-abc\xE3\x80\x82right", 1) + EditorRule("left-abcright");
    SetUiRules(fake, R"p(No Error\n)p", rules.Data());
    const ToolResult inserted = CallTool(CreateUiActionTool(),
        R"({"action":"text","inputText":"abc"})", &fake.Settings(), nullptr);
    REQUIRE(!inserted.IsError());
    CHECK(DataOf(inserted).GetText("fieldText") == "left-abcright");
    CHECK(fake.HdcCalls().Serialize().Contains("keyEvent 2055"));

    FakeDeveco retry("UiMarkedRetry");
    REQUIRE(retry.IsReady());
    const String retryRules = String(demoWindow) + EditorRule("abc\xE3\x80\x82", 2) +
        EditorRule("abc\xEF\xBC\x81", 1) + EditorRule("abc");
    SetUiRules(retry, R"p(No Error\n)p", retryRules.Data());
    const ToolResult corrected = CallTool(CreateUiActionTool(),
        R"({"action":"text","inputText":"abc","clearFirst":true})", &retry.Settings(), nullptr);
    REQUIRE(!corrected.IsError());
    CHECK(DataOf(corrected).GetText("fieldText") == "abc");
}

TEST_CASE(UiActionRejectsPartialAppendOfExistingText) {
    FakeDeveco fake("UiActionRejectsPartialAppendOfExistingText");
    REQUIRE(fake.IsReady());
    // The old value already contains "abc". Only one more character fits.
    const String rules = String(demoWindow) + EditorRule("abcde", 1) + EditorRule("abcdea");
    SetUiRules(fake, R"p(No Error\n)p", rules.Data());
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"({"action":"text","inputText":"abc","clearFirst":false})", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    const String calls = fake.HdcCalls().Serialize();
    CHECK(calls.Contains("uiInput text"));
    CHECK(!calls.Contains("keyEvent 2055"));
    CHECK(!calls.Contains("keyEvent 2072 2017"));
}

TEST_CASE(UiActionIndexAloneDoesNotTargetFocusedEditor) {
    FakeDeveco fake("UiIndexAlone");
    REQUIRE(fake.IsReady());
    const ToolResult reply = CallTool(CreateUiActionTool(),
        R"({"action":"text","inputText":"new","index":0,"clearFirst":true})", &fake.Settings(), nullptr);
    CHECK(reply.IsError());
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
}

TEST_CASE(UiActionSearchSelectorTargetsOffsetChild) {
    FakeDeveco fake("UiActionSearchSelectorTargetsOffsetChild");
    REQUIRE(fake.IsReady());
    // The center of the Search container is over a button, outside its editor.
    const String layout = R"({"attributes":{"type":"root","bundleName":"com.example.demo","hostWindowId":"62"},"children":[)"
        R"({"attributes":{"type":"Search","id":"board_search","bounds":"[0,0][100,40]","focused":"true"},"children":[)"
        R"({"attributes":{"type":"SearchField","id":"field","bounds":"[5,0][35,40]","text":""}},)"
        R"({"attributes":{"type":"Button","id":"voice","bounds":"[35,0][75,40]"}}]}]})";
    JsonValue initial = JsonValue::NewObject();
    initial.SetText("match", "dumpLayout");
    initial.SetInteger("uses", 2);
    initial.SetText("output", String("DumpLayout saved to:/x\nharmonyMcpFile\n") + layout);
    JsonValue updated = JsonValue::NewObject();
    updated.SetText("match", "dumpLayout");
    updated.SetText("output", String("DumpLayout saved to:/x\nharmonyMcpFile\n") + layout.Replace("\"text\":\"\"", "\"text\":\"MCP\""));
    const String rules = String(demoWindow) + initial.Serialize() + "," + updated.Serialize() + ",";
    SetUiRules(fake, R"p(No Error\n)p", rules.Data());
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"({"action":"text","id":"board_search","inputText":"MCP","clearFirst":true})", &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger("x"), 20);
    CHECK_INTEGER(data.GetInteger("y"), 20);
    CHECK_TEXT(data.GetText("fieldText").Data(), "MCP");
    const String calls = fake.HdcCalls().Serialize();
    CHECK(calls.Contains("uiInput click 20 20"));
    CHECK(!calls.Contains("uiInput click 50 20"));
}

TEST_CASE(UiActionSearchAmbiguityStaysLocal) {
    FakeDeveco fake("UiActionSearchAmbiguityStaysLocal");
    REQUIRE(fake.IsReady());
    const String rules = String(demoWindow) +
        R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\"},\"children\":[{\"attributes\":{\"type\":\"Search\",\"id\":\"search\",\"bounds\":\"[0,0][50,40]\"},\"children\":[{\"attributes\":{\"type\":\"SearchField\"}},{\"attributes\":{\"type\":\"SearchField\"}}]},{\"attributes\":{\"type\":\"TextInput\",\"id\":\"input\",\"text\":\"ok\",\"focused\":\"true\",\"bounds\":\"[50,50][90,60]\"}}]}"},)p";
    SetUiRules(fake, R"p(No Error\n)p", rules.Data());
    CHECK(CallTool(CreateUiActionTool(), R"({"action":"text","id":"search","inputText":"no"})",
        &fake.Settings(), nullptr).IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
    CHECK(!CallTool(CreateUiActionTool(), R"({"action":"text","id":"input","inputText":"ok","clearFirst":true})",
        &fake.Settings(), nullptr).IsError());
}

TEST_CASE(UiActionReadsNestedSearchField) {
    FakeDeveco fake("UiActionReadsNestedSearchField");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\"},\"children\":[{\"attributes\":{\"type\":\"Search\",\"id\":\"board_search\",\"focused\":\"true\",\"bounds\":\"[0,0][90,50]\"},\"children\":[{\"attributes\":{\"type\":\"SearchField\",\"text\":\"MCP\"}}]},{\"attributes\":{\"type\":\"Column\",\"focused\":\"true\"}}]}"},)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","id":"board_search","inputText":"MCP","clearFirst":true,"app":"com.example.demo"})json",
        &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    CHECK_TEXT(DataOf(result).GetText("fieldText").Data(), "MCP");
}

TEST_CASE(UiActionUnknownFocusDoesNotClear) {
    FakeDeveco fake("UiActionUnknownFocus");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p", "");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","app":"com.example.demo","clearFirst":true,"inputText":"hello"})json",
        &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("Nothing was typed"));
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
}

TEST_CASE(UiActionTextBlocked) {
    FakeDeveco fake("UiActionTextBlocked");
    REQUIRE(fake.IsReady());
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        R"p({"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nkeyboard0 0 79 63 1 102 0 111 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 63\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard\n"},)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"id\":\"input\",\"inputText\":\"hello\"}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK_TEXT(
        TextOf(result).Data(),
        "The window keyboard0 of com.example.keyboard took the keyboard. Nothing was typed. Answer or close this window, then try again.");
    const JsonValue calls = fake.HdcCalls();
    for (size_t i = 0; i < calls.Count(); ++i) {
        CHECK(!CallLine(calls, i).Contains(String("uiInput text")));
    }
}

TEST_CASE(UiActionWrongWindowSameApp) {
    FakeDeveco fake("UiActionWrongWindowSameApp");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 63 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 63\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p");
    const ToolResult result = CallTool(CreateUiActionTool(),
        R"json({"action":"text","app":"com.example.demo","windowId":62,"clearFirst":true,"inputText":"hello"})json",
        &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(!fake.HdcCalls().Serialize().Contains("uiInput"));
}

TEST_CASE(UiActionTextInterrupted) {
    FakeDeveco fake("UiActionTextInterrupted");
    REQUIRE(fake.IsReady());
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        R"p({"match":"hidumper","uses":2,"output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},{"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nkeyboard0 0 79 63 1 102 0 111 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 63\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard\n"},)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"id\":\"input\",\"inputText\":\"hello\"}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("The window keyboard0 of com.example.keyboard took the keyboard. The typed text may be incomplete")));
    CHECK(TextOf(result).EndsWith(String("Check the field before retrying.")));
}

TEST_CASE(UiActionTextWaitsForKeyboard) {
    FakeDeveco fake("UiActionTextWaitsForKeyboard");
    REQUIRE(fake.IsReady());
    // After the pointer check, only the second keyboard poll sees the keyboard.
    const String initial = EditorRule("", 2);
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        (initial + R"p({"match":"ime -g","output":"The current input method is: com.example.keyboard, status: BASIC_MODE\n"},{"match":"hidumper","uses":2,"output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},{"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nstatusBar0 0 79 63 1 102 0 950 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard:input\n"},)p").Data());
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"id\":\"input\",\"inputText\":\"hello\"}",
        &fake.Settings(),
        nullptr);
    CHECK(!result.IsError());
    const JsonValue calls = fake.HdcCalls();
    size_t listCount = 0;
    size_t listsBeforeTyping = 0;
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).Contains(String("hidumper"))) {
            ++listCount;
        }
        if (CallLine(calls, i).Contains(String("uiInput text"))) {
            listsBeforeTyping = listCount;
        }
    }
    CHECK_INTEGER(listsBeforeTyping, 4);
    CHECK_INTEGER(listCount, 5);
}

TEST_CASE(UiActionTextLateFocus) {
    FakeDeveco fake("UiActionTextLateFocus");
    REQUIRE(fake.IsReady());
    // After the click, window 63 gains focus before it appears in the table.
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        R"p({"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},)p"
        R"p({"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nFocus window: 63\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"},{"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 0 0 100 100 ] [ 0 0 ]\nkeyboard0 0 79 63 1 102 0 111 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 63\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard\n"},)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"id\":\"input\",\"inputText\":\"hello\"}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains(String("Nothing was typed.")));
}

TEST_CASE(UiActionRefused) {
    FakeDeveco fake("UiActionRefused");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(Invalid parameters. \n\nUSAGE :)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"x\":5,\"y\":6}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The device refused the action: Invalid parameters.");
}

TEST_CASE(UiActionChecks) {
    FakeDeveco fake("UiActionChecks");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult missingTarget = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\"}",
        &fake.Settings(),
        nullptr);
    CHECK(missingTarget.IsError());
    CHECK_TEXT(TextOf(missingTarget).Data(), "The action click needs a control or x and y.");
    const ToolResult halfPoint = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"x\":5}",
        &fake.Settings(),
        nullptr);
    CHECK(halfPoint.IsError());
    CHECK_TEXT(TextOf(halfPoint).Data(), "x and y belong together.");
    const ToolResult bothTargets = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"click\",\"x\":5,\"y\":6,\"id\":\"add\"}",
        &fake.Settings(),
        nullptr);
    CHECK(bothTargets.IsError());
    CHECK_TEXT(TextOf(bothTargets).Data(), "Use either a control or x and y.");
    CHECK_INTEGER(fake.HdcCalls().Count(), 0u);
}

}  // namespace HarmonyMcp
