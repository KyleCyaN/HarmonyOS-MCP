#include "Tools/UiActionTool.h"

#include "Adapters/AppClient.h"
#include "Adapters/HdcClient.h"
#include "Adapters/UiInspector.h"
#include "App/Configuration.h"
#include "Tools/ToolSupport.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

struct KeyName {
    const char* name;
    int64_t code;
};

const KeyName keyNames[] = {
    {"Home", 1},
    {"Back", 2},
    {"VolumeUp", 16},
    {"VolumeDown", 17},
    {"Power", 18},
    {"Up", 2012},
    {"Down", 2013},
    {"Left", 2014},
    {"Right", 2015},
    {"Comma", 2043},
    {"Period", 2044},
    {"Alt", 2045},
    {"Shift", 2047},
    {"Tab", 2049},
    {"Space", 2050},
    {"Enter", 2054},
    {"Backspace", 2055},
    {"PageUp", 2068},
    {"PageDown", 2069},
    {"Escape", 2070},
    {"Esc", 2070},
    {"Delete", 2071},
    {"Ctrl", 2072},
    {"Control", 2072},
    {"CapsLock", 2074},
    {"Meta", 2076},
    {"Win", 2076},
    {"MoveHome", 2081},
    {"MoveEnd", 2082},
    {"End", 2082},
    {"Insert", 2083},
};

bool HasOnlyAscii(const String& inputText) {
    for (size_t i = 0; i < inputText.Length(); ++i) {
        if (static_cast<unsigned char>(inputText[i]) >= 0x80) {
            return false;
        }
    }
    return true;
}

String FirstLine(const String& output) {
    const Array<String> lines = output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (!line.IsEmpty()) {
            return line;
        }
    }
    return String();
}

// uitest prints "No Error" for every step that succeeded.
bool CheckUiTestOutput(const String& output, String& problem) {
    const Array<String> lines = output.SplitLines();
    bool sawLine = false;
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (line.IsEmpty()) {
            continue;
        }
        sawLine = true;
        if (line != String("No Error")) {
            problem = String("The device refused the action: ") + line;
            return false;
        }
    }
    if (!sawLine) {
        problem = String("The device did not confirm the action.");
        return false;
    }
    return true;
}

bool CheckUiInputOutput(const String& output, String& problem) {
    if (output.Contains(String("move to"))) {
        return true;
    }
    problem = String("The device refused the action: ") + FirstLine(output);
    return false;
}

// The window that has the keyboard. False when the device does not tell it. A window that just opens gets the
// focus before the device lists it, so an unknown focus is read again.
bool FindFocusedWindow(const UiInspector& inspector, const Event* cancellation, WindowEntry& focusedWindow) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (attempt > 0 && !PauseFor(cancellation, 400)) {
            return false;
        }
        Array<WindowEntry> windows;
        String problem;
        if (!inspector.ReadWindows(windows, problem)) {
            return false;
        }
        for (size_t i = 0; i < windows.Count(); ++i) {
            if (windows[i].focused && !windows[i].bundleName.IsEmpty()) {
                focusedWindow = windows[i];
                return true;
            }
        }
    }
    return false;
}

// Bundle name of the keyboard app, empty when the device does not tell it.
String ReadKeyboardApp(const HdcClient& client, const String& serial) {
    const HdcOutcome outcome = client.Shell(serial, String("ime -g"), 10000);
    if (!outcome.succeeded) {
        return String();
    }
    const String label("input method is:");
    const size_t labelIndex = outcome.output.IndexOf(label);
    if (labelIndex == String::notFound) {
        return String();
    }
    String name = FirstLine(outcome.output.Substring(labelIndex + label.Length()));
    const size_t commaIndex = name.IndexOf(String(","));
    if (commaIndex != String::notFound) {
        name = name.Substring(0, commaIndex).Trim();
    }
    return IsValidBundleName(name) ? name : String();
}

// The first click on a field starts the keyboard app. Keys that arrive too early open its terms and get lost.
// It is ready when it shows a window. False when the operation was cancelled.
bool WaitForKeyboard(const HdcClient& client, const String& serial, const UiInspector& inspector, const Event* cancellation) {
    const String keyboardApp = ReadKeyboardApp(client, serial);
    const uint64_t start = GetTickCount64();
    while (!keyboardApp.IsEmpty() && GetTickCount64() - start < 6000) {
        Array<WindowEntry> windows;
        String problem;
        if (!inspector.ReadWindows(windows, problem)) {
            break;
        }
        for (size_t i = 0; i < windows.Count(); ++i) {
            if (windows[i].bundleName == keyboardApp && windows[i].layer >= 0) {
                return PauseFor(cancellation, 800);
            }
        }
        if (!PauseFor(cancellation, 300)) {
            return false;
        }
    }
    return PauseFor(cancellation, 1500);
}

String DescribeFocusLoss(const WindowEntry& window, const char* consequence) {
    return String("The window ") + window.name + String(" of ") + window.bundleName + String(" took the keyboard. ") + String(consequence);
}

class UiActionTool : public Tool {
public:
    ToolDescription Describe() const override {
        return MakeToolDescription(
            "ui_action",
            "Use the user interface",
            "Clicks, types, swipes, scrolls and presses keys on a device. The target is a control found by text, contains, id or type, or a point in screen pixels. Several matching controls are reported so that you can choose one with index.",
            "{\"type\":\"object\",\"properties\":{"
            "\"action\":{\"type\":\"string\",\"enum\":[\"click\",\"doubleClick\",\"longClick\",\"rightClick\",\"hover\",\"scroll\",\"swipe\",\"drag\",\"text\",\"key\"],\"description\":\"rightClick, hover and scroll use a mouse and are for computers.\"},"
            "\"text\":{\"type\":\"string\",\"maxLength\":500,\"description\":\"Whole text of the control.\"},"
            "\"contains\":{\"type\":\"string\",\"maxLength\":500,\"description\":\"Part of the text, description or hint, ignoring case.\"},"
            "\"id\":{\"type\":\"string\",\"maxLength\":200,\"description\":\"Id of the control in the source code.\"},"
            "\"type\":{\"type\":\"string\",\"maxLength\":100,\"description\":\"Type of the control, for example Button.\"},"
            "\"app\":{\"type\":\"string\",\"maxLength\":128,\"description\":\"Only windows of this bundle name.\"},"
            "\"windowId\":{\"type\":\"integer\",\"minimum\":1},"
            "\"index\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":1000,\"description\":\"Which of several matching controls, starting with 0.\"},"
            "\"x\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000,\"description\":\"Point in screen pixels instead of a control.\"},"
            "\"y\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000,\"description\":\"Point in screen pixels instead of a control.\"},"
            "\"toX\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000,\"description\":\"End point of swipe and drag.\"},"
            "\"toY\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000,\"description\":\"End point of swipe and drag.\"},"
            "\"speed\":{\"type\":\"integer\",\"minimum\":200,\"maximum\":40000,\"description\":\"Pixels per second of swipe and drag. Default 600.\"},"
            "\"steps\":{\"type\":\"integer\",\"minimum\":-50,\"maximum\":50,\"description\":\"Wheel steps of scroll; positive scrolls down. Default 3.\"},"
            "\"inputText\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":4000,\"description\":\"Text for the action text. Without a target it goes to the focused control.\"},"
            "\"clearFirst\":{\"type\":\"boolean\",\"description\":\"Remove the old text first. Default false.\"},"
            "\"keys\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":3,\"items\":{\"type\":\"string\"},\"description\":\"Keys pressed together for the action key, for example [\\\"Ctrl\\\", \\\"A\\\"]. Names: A-Z, 0-9, F1-F12, Enter, Escape, Tab, Space, Backspace, Delete, Up, Down, Left, Right, PageUp, PageDown, MoveHome, MoveEnd, Ctrl, Shift, Alt, Win, Back, Home.\"},"
            "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"required\":[\"action\"],\"additionalProperties\":false}");
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String action = arguments.GetText(String("action"));
        const String app = arguments.GetText(String("app"));
        const int64_t windowId = arguments.GetInteger(String("windowId"), 0);
        UiSelector selector;
        selector.text = arguments.GetText(String("text"));
        selector.containedText = arguments.GetText(String("contains"));
        selector.identifier = arguments.GetText(String("id"));
        selector.type = arguments.GetText(String("type"));
        const bool hasSelector = HasCondition(selector);
        const bool hasX = arguments.Find(String("x")) != nullptr;
        const bool hasY = arguments.Find(String("y")) != nullptr;
        const bool hasToX = arguments.Find(String("toX")) != nullptr;
        const bool hasToY = arguments.Find(String("toY")) != nullptr;
        const bool hasIndex = arguments.Find(String("index")) != nullptr;
        const int64_t index = arguments.GetInteger(String("index"), 0);
        int64_t x = arguments.GetInteger(String("x"), 0);
        int64_t y = arguments.GetInteger(String("y"), 0);
        const int64_t toX = arguments.GetInteger(String("toX"), 0);
        const int64_t toY = arguments.GetInteger(String("toY"), 0);
        const int64_t speed = arguments.GetInteger(String("speed"), 600);
        const int64_t steps = arguments.GetInteger(String("steps"), 3);
        const String inputText = arguments.GetText(String("inputText"));
        const bool clearFirst = arguments.GetBoolean(String("clearFirst"), false);
        const JsonValue* keys = arguments.Find(String("keys"));

        if (hasX != hasY) {
            return ToolResult::Failure(String("x and y belong together."));
        }
        if (hasToX != hasToY) {
            return ToolResult::Failure(String("toX and toY belong together."));
        }
        const bool hasPoint = hasX && hasY;
        if (hasPoint && hasSelector) {
            return ToolResult::Failure(String("Use either a control or x and y."));
        }
        const bool hasTarget = hasSelector || hasPoint;
        if (action == String("key")) {
            if (hasTarget) {
                return ToolResult::Failure(String("The action key goes to the focused control and has no target."));
            }
        } else if (action == String("text")) {
            if (inputText.IsEmpty()) {
                return ToolResult::Failure(String("The action text needs inputText."));
            }
        } else {
            if (!hasTarget) {
                return ToolResult::Failure(String("The action ") + action + String(" needs a control or x and y."));
            }
        }
        if (action == String("swipe") || action == String("drag")) {
            if (!hasToX || !hasToY) {
                return ToolResult::Failure(String("The action ") + action + String(" needs toX and toY."));
            }
        }
        Array<int64_t> keyCodes;
        if (action == String("key")) {
            if (keys == nullptr || keys->Count() == 0) {
                return ToolResult::Failure(String("The action key needs keys."));
            }
            for (size_t i = 0; i < keys->Count(); ++i) {
                const String name = keys->ItemAt(i).AsText();
                const int64_t code = FindKeyCode(name);
                if (code < 0) {
                    return ToolResult::Failure(String("Unknown key: ") + name);
                }
                keyCodes.Push(code);
            }
        }
        if (action == String("scroll") && steps == 0) {
            return ToolResult::Failure(String("steps must not be 0."));
        }
        if (!app.IsEmpty() && !IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        const HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        const UiInspector inspector(client, serial);
        bool targetControl = false;
        String controlDescription;
        String targetApp = app;
        if (hasSelector) {
            Array<UiNode> nodes;
            if (!inspector.ReadTree(app, windowId, nodes, problem)) {
                return ToolResult::Failure(problem);
            }
            if (nodes.IsEmpty()) {
                return ToolResult::Failure(DescribeEmptyTree(app, windowId));
            }
            const Array<size_t> matches = FindNodes(nodes, selector);
            if (matches.Count() == 0) {
                return ToolResult::Failure(String("No control matches. Look at the screen with ui_tree."));
            }
            if (matches.Count() > 1 && !hasIndex) {
                String message = String::Format("%zu controls match; choose one with index:", matches.Count());
                for (size_t i = 0; i < matches.Count() && i < 10; ++i) {
                    message.Append(String::Format("\n%zu: ", i));
                    message.Append(DescribeNode(nodes[matches[i]]));
                }
                return ToolResult::Failure(message);
            }
            if (index < 0 || static_cast<size_t>(index) >= matches.Count()) {
                return ToolResult::Failure(String::Format("index is too large; %zu controls match.", matches.Count()));
            }
            const UiNode& node = nodes[matches[static_cast<size_t>(index)]];
            controlDescription = DescribeNode(node);
            targetApp = node.bundleName;
            targetControl = true;
            x = (node.area.left + node.area.right) / 2;
            y = (node.area.top + node.area.bottom) / 2;
        }
        const String pointText = String::Format("%lld %lld", static_cast<long long>(x), static_cast<long long>(y));
        const String pointCommand = String("uitest uiInput click ") + pointText;
        String command;
        bool usesUiInput = false;
        bool pastedSign = false;
        if (action == String("click") || action == String("doubleClick") || action == String("longClick")) {
            const char* verb = "click";
            if (action == String("doubleClick")) {
                verb = "doubleClick";
            } else if (action == String("longClick")) {
                verb = "longClick";
            }
            command = String("uitest uiInput ") + String(verb) + String(" ") + pointText;
        } else if (action == String("swipe") || action == String("drag")) {
            const char* verb = action == String("swipe") ? "swipe" : "drag";
            command = String("uitest uiInput ") + String(verb) + String(" ") + pointText
                + String::Format(" %lld %lld %lld", static_cast<long long>(toX), static_cast<long long>(toY), static_cast<long long>(speed));
        } else if (action == String("key")) {
            command = String("uitest uiInput keyEvent");
            for (size_t i = 0; i < keyCodes.Count(); ++i) {
                command.Append(String::Format(" %lld", static_cast<long long>(keyCodes[i])));
            }
        } else if (action == String("rightClick") || action == String("hover") || action == String("scroll")) {
            usesUiInput = true;
            command = String("uinput -M -m ") + pointText;
            if (action == String("rightClick")) {
                command.Append(String(" -c 1"));
            } else if (action == String("scroll")) {
                command.Append(String::Format(" -s %lld", static_cast<long long>(steps * 15)));
            }
        } else {
            pastedSign = HasOnlyAscii(inputText);
            if (clearFirst) {
                command.Append("uitest uiInput keyEvent 2072 2017; uitest uiInput keyEvent 2055; ");
            }
            command.Append("uitest uiInput text ");
            command.Append(QuoteShellArgument(inputText));
            if (pastedSign) {
                command.Append("\xE3\x80\x82; sleep 0.3; uitest uiInput keyEvent 2055");
            }
        }
        WindowEntry startWindow;
        bool knowsFocus = false;
        if (action == String("text")) {
            if (hasTarget) {
                const HdcOutcome clickOutcome = client.Shell(serial, pointCommand, 30000);
                if (!clickOutcome.succeeded) {
                    return ToolResult::Failure(clickOutcome.problem);
                }
                if (!CheckUiTestOutput(clickOutcome.output, problem)) {
                    return ToolResult::Failure(problem);
                }
                if (!WaitForKeyboard(client, serial, inspector, context.cancellation)) {
                    return ToolResult::Failure(String("The operation was cancelled."));
                }
            }
            knowsFocus = FindFocusedWindow(inspector, context.cancellation, startWindow);
            if (knowsFocus && !targetApp.IsEmpty() && startWindow.bundleName != targetApp) {
                return ToolResult::Failure(DescribeFocusLoss(startWindow, "Nothing was typed. Answer or close this window, then try again."));
            }
        }
        const HdcOutcome outcome = client.Shell(serial, command, 30000);
        if (!outcome.succeeded) {
            return ToolResult::Failure(outcome.problem);
        }
        if (usesUiInput) {
            if (!CheckUiInputOutput(outcome.output, problem)) {
                return ToolResult::Failure(problem);
            }
        } else if (!CheckUiTestOutput(outcome.output, problem)) {
            return ToolResult::Failure(problem);
        }
        if (action == String("text")) {
            const String expectedApp = knowsFocus ? startWindow.bundleName : targetApp;
            WindowEntry endWindow;
            if (!expectedApp.IsEmpty() && FindFocusedWindow(inspector, context.cancellation, endWindow) && endWindow.bundleName != expectedApp) {
                return ToolResult::Failure(DescribeFocusLoss(
                    endWindow,
                    "The typed text may be incomplete or end with an extra \xE3\x80\x82 sign. Answer or close this window, then type again with clearFirst=true."));
            }
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("action"), action);
        if (hasTarget) {
            data.SetInteger(String("x"), x);
            data.SetInteger(String("y"), y);
        }
        if (targetControl) {
            data.SetText(String("control"), controlDescription);
        }
        if (action == String("text")) {
            Array<UiNode> nodes;
            String ignoredProblem;
            if (inspector.ReadTree(app, windowId, nodes, ignoredProblem)) {
                String fieldText;
                bool hasField = false;
                for (size_t i = 0; i < nodes.Count(); ++i) {
                    if (nodes[i].focused && nodes[i].depth > 0) {
                        fieldText = nodes[i].text;
                        hasField = true;
                    }
                }
                if (hasField) {
                    data.SetText(String("fieldText"), fieldText);
                }
            }
        }
        return ToolResult::SuccessWithData(data);
    }
};

}  // namespace

int64_t FindKeyCode(const String& name) noexcept {
    if (name.Length() == 1) {
        const char character = name[0];
        if (character >= 'A' && character <= 'Z') {
            return 2017 + (character - 'A');
        }
        if (character >= 'a' && character <= 'z') {
            return 2017 + (character - 'a');
        }
        if (character >= '0' && character <= '9') {
            return 2000 + (character - '0');
        }
        return -1;
    }
    const String lowered = name.ToLower();
    if (lowered.Length() >= 2 && lowered.Length() <= 3 && lowered[0] == 'f'
        && lowered[1] >= '0' && lowered[1] <= '9') {
        const size_t digitCount = lowered.Length() - 1;
        if (digitCount == 1) {
            const int digit = lowered[1] - '0';
            if (digit >= 1 && digit <= 9) {
                return 2090 + (digit - 1);
            }
            return -1;
        }
        if (lowered[1] == '1' && lowered[2] >= '0' && lowered[2] <= '2') {
            return 2090 + 9 + (lowered[2] - '0');
        }
        return -1;
    }
    for (size_t i = 0; i < sizeof(keyNames) / sizeof(keyNames[0]); ++i) {
        if (lowered == String(keyNames[i].name).ToLower()) {
            return keyNames[i].code;
        }
    }
    return -1;
}

OwnedPointer<Tool> CreateUiActionTool() {
    return OwnedPointer<Tool>(new UiActionTool());
}

}  // namespace HarmonyMcp
