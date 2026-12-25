#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/UiActionTool.h"

namespace HarmonyMcp {

namespace {

// The device list rule comes first: every call starts with the selected serial.
// The rule text is JSON, so the output text is given in its escaped JSON form.
void SetUiRules(FakeDeveco& fake, const char* uiInputOutput, const char* windowRules = "") {
    const String rules = String(R"p([{"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},)p")
        + String(windowRules)
        + String(R"p({"match":"dumpLayout","output":"DumpLayout saved to:/x\nharmonyMcpFile\n{\"attributes\":{\"type\":\"\",\"bounds\":\"[0,0][3120,2080]\"},\"children\":[{\"attributes\":{\"type\":\"root\",\"bundleName\":\"com.example.demo\",\"hostWindowId\":\"62\",\"bounds\":\"[0,0][100,100]\"},\"children\":[{\"attributes\":{\"type\":\"Button\",\"id\":\"add\",\"text\":\"Add\",\"bounds\":\"[10,20][30,40]\"},\"children\":[]},{\"attributes\":{\"type\":\"TextInput\",\"id\":\"input\",\"text\":\"hello\",\"focused\":\"true\",\"bounds\":\"[50,50][90,60]\"},\"children\":[]},{\"attributes\":{\"type\":\"Text\",\"text\":\"Add\",\"bounds\":\"[0,60][20,80]\"},\"children\":[]}]}]}"},)p")
        + String(R"p({"match":"uinput","output":"move to 1 2\n"},)p")
        + String(R"p({"match":"uiInput","output":")p") + String(uiInputOutput) + String(R"p("}])p");
    fake.SetHdcRules(rules.Data());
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
    CHECK_INTEGER(pointCalls.Count(), calls.Count() + 2);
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
    CHECK(CallLine(rightCalls, rightCalls.Count() - 1).EndsWith(String("uinput -M -m 5 6 -c 1")));

    const ToolResult scrollResult = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"scroll\",\"x\":5,\"y\":6,\"steps\":-2}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!scrollResult.IsError());
    const JsonValue scrollCalls = fake.HdcCalls();
    CHECK(CallLine(scrollCalls, scrollCalls.Count() - 1).EndsWith(String("-s -30")));

    const ToolResult hoverResult = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"hover\",\"x\":5,\"y\":6}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!hoverResult.IsError());
    const JsonValue hoverCalls = fake.HdcCalls();
    CHECK(CallLine(hoverCalls, hoverCalls.Count() - 1).EndsWith(String("-m 5 6")));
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

TEST_CASE(UiActionText) {
    FakeDeveco fake("UiActionText");
    REQUIRE(fake.IsReady());
    SetUiRules(fake, R"p(No Error\n)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"id\":\"input\",\"inputText\":\"it's\",\"clearFirst\":true}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(MemberText(data, "fieldText").Data(), "hello");
    CHECK(!FindLineStartingWith(fake.HdcCalls(), "-t 127.0.0.1:5555 shell uitest uiInput click 70 55").IsEmpty());
    const String textLine = FindLineStartingWith(fake.HdcCalls(), "-t 127.0.0.1:5555 shell eval");
    REQUIRE(!textLine.IsEmpty());
    CHECK(!textLine.Contains(String("click")));
    const size_t clearIndex = textLine.IndexOf(String("keyEvent 2072 2017"));
    const size_t typeIndex = textLine.IndexOf(String("uiInput text"));
    REQUIRE(clearIndex != String::notFound);
    REQUIRE(typeIndex != String::notFound);
    CHECK(clearIndex < typeIndex);

    const ToolResult withoutTarget = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"inputText\":\"hello\"}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!withoutTarget.IsError());
    const JsonValue withoutTargetData = DataOf(withoutTarget);
    CHECK(withoutTargetData.Find(String("x")) == nullptr);
}

TEST_CASE(UiActionTextBlocked) {
    FakeDeveco fake("UiActionTextBlocked");
    REQUIRE(fake.IsReady());
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        R"p({"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nkeyboard0 0 79 63 1 102 0 111 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 63\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard\n"},)p");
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

TEST_CASE(UiActionTextInterrupted) {
    FakeDeveco fake("UiActionTextInterrupted");
    REQUIRE(fake.IsReady());
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        R"p({"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nFocus window: 62\nharmonyMcpProcesses\n77 com.example.demo\n"},{"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nkeyboard0 0 79 63 1 102 0 111 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 63\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard\n"},)p");
    const ToolResult result = CallTool(
        CreateUiActionTool(),
        "{\"action\":\"text\",\"id\":\"input\",\"inputText\":\"hello\"}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("The window keyboard0 of com.example.keyboard took the keyboard. The typed text may be incomplete")));
    CHECK(TextOf(result).EndsWith(String("then type again with clearFirst=true.")));
}

TEST_CASE(UiActionTextWaitsForKeyboard) {
    FakeDeveco fake("UiActionTextWaitsForKeyboard");
    REQUIRE(fake.IsReady());
    // The keyboard shows its window only in the second list.
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        R"p({"match":"ime -g","output":"The current input method is: com.example.keyboard, status: BASIC_MODE\n"},{"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nFocus window: 62\nharmonyMcpProcesses\n77 com.example.demo\n"},{"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nstatusBar0 0 79 63 1 102 0 950 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 62\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard:input\n"},)p");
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
    CHECK_INTEGER(listsBeforeTyping, 3);
    CHECK_INTEGER(listCount, 4);
}

TEST_CASE(UiActionTextLateFocus) {
    FakeDeveco fake("UiActionTextLateFocus");
    REQUIRE(fake.IsReady());
    // The focused window 63 is missing in the first list.
    SetUiRules(
        fake,
        R"p(No Error\n)p",
        R"p({"match":"hidumper","uses":1,"output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nFocus window: 63\nharmonyMcpProcesses\n77 com.example.demo\n"},{"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nkeyboard0 0 79 63 1 102 0 111 0 [ 0 0 40 20 ] [ 0 0 ]\nFocus window: 63\nharmonyMcpProcesses\n77 com.example.demo\n79 com.example.keyboard\n"},)p");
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
