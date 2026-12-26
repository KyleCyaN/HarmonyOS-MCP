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
    const String trimmed = output.Trim();
    const size_t newline = trimmed.LastIndexOf('\n');
    const String lower = trimmed.ToLower();
    if (newline != String::notFound && trimmed.Substring(newline + 1) == "harmonyMcpMouseExit=0" &&
        lower.Contains("move to") && !lower.Contains("error") && !lower.Contains("fail") &&
        !lower.Contains("invalid") && !lower.Contains("usage:") && !lower.Contains("unknown") &&
        !lower.Contains("not found") && !lower.Contains("not support") && !lower.Contains("unsupported") &&
        !lower.Contains("wrong number") && !lower.Contains("denied") && !lower.Contains("out of range")) {
        return true;
    }
    problem = "The device did not confirm the entire mouse operation.";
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
        bool countMatches = false;
        if (!inspector.ReadWindowsWithin(windows, problem, 0, true, &countMatches)) {
            return false;
        }
        const WindowEntry* focused = nullptr;
        for (const WindowEntry& window : windows) {
            if (!window.focused) {
                continue;
            }
            if (focused != nullptr || window.layer < 0 || !HasSize(window.area) || window.bundleName.IsEmpty() ||
                window.windowId <= 0 || window.processId <= 0) {
                return false;
            }
            focused = &window;
        }
        if (focused != nullptr) {
            focusedWindow = *focused;
            return true;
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

bool MatchesScope(const WindowEntry& window, const String& app, int64_t windowId) {
    return (app.IsEmpty() || window.bundleName == app) && (windowId == 0 || window.windowId == windowId);
}

bool Inside(const UiArea& area, int64_t x, int64_t y) {
    return x >= area.left && x < area.right && y >= area.top && y < area.bottom;
}

// Clip the segment to the pixel cells of the other window. A drag can
// cross an obstruction even when both endpoints are clear.
bool ClipAxis(int64_t from, int64_t to, int64_t low, int64_t high, double& first, double& last) {
    if (from == to) {
        return from >= low && from < high;
    }
    const double delta = static_cast<double>(to - from);
    const double a = (static_cast<double>(low - from) - 0.5) / delta;
    const double b = (static_cast<double>(high - from) - 0.5) / delta;
    const double entry = a < b ? a : b;
    const double leave = a < b ? b : a;
    if (entry > first) {
        first = entry;
    }
    if (leave < last) {
        last = leave;
    }
    return first <= last;
}

bool CheckPointerTarget(const UiInspector& inspector, const String& app, int64_t windowId, bool dialogControl,
                        int64_t x, int64_t y, int64_t endX, int64_t endY, WindowEntry& target, String& problem) {
    Array<WindowEntry> windows;
    // Some releases include unlisted sessions in the total. Use actual rows
    // to establish the target and reject malformed rows or known occlusion.
    bool countMatches = false;
    if (!inspector.ReadWindowsWithin(windows, problem, 0, true, &countMatches)) {
        return false;
    }
    const WindowEntry* hit = nullptr;
    const WindowEntry* focused = nullptr;
    for (const WindowEntry& window : windows) {
        if (window.focused) {
            if (focused) {
                problem = "The device reported conflicting keyboard focus.";
                return false;
            }
            focused = &window;
        }
        if (window.displayId != 0 || window.layer < 0 || IsSceneBoardSurface(window) ||
            !Inside(window.area, x, y)) {
            continue;
        }
        if (!hit || window.layer > hit->layer) {
            hit = &window;
        }
    }
    if (x < 0 || y < 0 || !hit || hit->windowId <= 0 || hit->processId <= 0 || hit->bundleName.IsEmpty() ||
        !MatchesScope(*hit, app, windowId) || !Inside(hit->area, endX, endY)) {
        problem = "The pointer does not hit the requested window on the default display.";
        return false;
    }
    // SceneBoard's first-launch dialog can own the topmost control while
    // keyboard focus stays in the application underneath it.
    const bool systemDialog = dialogControl && hit->bundleName == "com.ohos.sceneboard" &&
        hit->name == "ARK_APP_SUBWINDOW_En" && hit->windowId == windowId;
    if ((!app.IsEmpty() || windowId > 0) && hit != focused && !systemDialog) {
        problem = "Cannot verify focus in the requested window. No action was sent.";
        return false;
    }
    for (const WindowEntry& other : windows) {
        if (&other == hit || other.displayId != 0 || other.layer < hit->layer ||
            !HasSize(other.area) || IsSceneBoardSurface(other)) {
            continue;
        }
        double first = 0.0;
        double last = 1.0;
        if (ClipAxis(x, endX, other.area.left, other.area.right, first, last) &&
            ClipAxis(y, endY, other.area.top, other.area.bottom, first, last)) {
            problem = "Another window may cover the pointer path. No action was sent.";
            return false;
        }
    }
    target = *hit;
    return true;
}

bool IsInput(const UiNode& node) {
    return node.enabled && (node.type == "TextInput" || node.type == "TextArea" || node.type == "SearchField" ||
                            node.type == "Search" || node.type == "RichEditor");
}

// A selector's index is not an identity. Without an id, only accept a unique field
// with stable attributes and bounds. A named field can move as the keyboard opens.
bool SameInput(const UiNode& actual, const UiNode& expected) {
    if (actual.bundleName != expected.bundleName || actual.windowId != expected.windowId ||
        actual.type != expected.type || actual.identifier != expected.identifier) {
        return false;
    }
    return !expected.identifier.IsEmpty() ||
        (actual.hint == expected.hint && actual.description == expected.description &&
         actual.area.left == expected.area.left && actual.area.right == expected.area.right &&
         actual.area.top == expected.area.top && actual.area.bottom == expected.area.bottom);
}

bool UniqueInput(const Array<UiNode>& nodes, const UiNode& selected) {
    if (!IsInput(selected) || selected.bundleName.IsEmpty() || selected.windowId <= 0) {
        return false;
    }
    for (const UiNode& node : nodes) {
        if (&node != &selected && node.windowId == selected.windowId && node.bundleName == selected.bundleName &&
            node.type == selected.type && node.identifier == selected.identifier &&
            (!node.identifier.IsEmpty() || (node.hint == selected.hint && node.description == selected.description))) {
            return false;
        }
    }
    return true;
}

// A Search and its SearchField child are one editor. The selector may
// identify either node while only the parent receives keyboard focus.
struct Editor {
    const UiNode* field = nullptr;
    const UiNode* value = nullptr;

    bool Contains(const UiNode& node) const {
        return &node == field || &node == value;
    }
};

enum class InputMatch { Selector, Point, Focus };

Editor FindEditor(const Array<UiNode>& nodes, const String& app, int64_t windowId, InputMatch mode,
                  const UiNode* selected = nullptr, int64_t x = 0, int64_t y = 0) {
    Editor result;
    size_t searchEnd = 0;
    for (size_t i = 0; i < nodes.Count(); ++i) {
        const UiNode& node = nodes[i];
        if ((node.type == "SearchField" && i < searchEnd) || (node.type != "Search" && !IsInput(node)) ||
            (!app.IsEmpty() && node.bundleName != app) || (windowId > 0 && node.windowId != windowId)) {
            continue;
        }
        Editor candidate{&node, &node};
        bool ambiguous = false;
        bool selectedChild = false;
        bool focusedChild = false;
        bool insideChild = false;
        bool boundedChild = false;
        if (node.type == "Search") {
            searchEnd = i + 1;
            for (; searchEnd < nodes.Count() && nodes[searchEnd].depth > node.depth; ++searchEnd) {
                const UiNode& child = nodes[searchEnd];
                if (child.type != "SearchField" || child.windowId != node.windowId || child.bundleName != node.bundleName) {
                    continue;
                }
                ambiguous = ambiguous || candidate.value != &node;
                candidate.value = &child;
                selectedChild = selectedChild || &child == selected;
                focusedChild = focusedChild || child.focused;
                boundedChild = boundedChild || HasSize(child.area);
                insideChild = insideChild || Inside(child.area, x, y);
            }
        }
        // The container can include clear and voice buttons outside its editable child.
        if ((mode == InputMatch::Selector && selected != &node && !selectedChild) ||
            (mode == InputMatch::Point && !(boundedChild ? insideChild : Inside(node.area, x, y))) ||
            (mode == InputMatch::Focus && !node.focused && !focusedChild)) {
            continue;
        }
        if (ambiguous || result.field || !candidate.value->enabled || !UniqueInput(nodes, node)) {
            return {};
        }
        result = candidate;
    }
    return result;
}

bool SendTextStep(const HdcClient& client, const String& serial, const String& command, String& problem) {
    const HdcOutcome outcome = client.Shell(serial, command, 30000);
    if (!outcome.succeeded || !CheckUiTestOutput(outcome.output, problem)) {
        // Neither the echoed command nor its output is safe to return for a text operation.
        problem = "The device did not confirm the text operation. Check the field before retrying.";
        return false;
    }
    return true;
}

bool ReadSameEditor(const UiInspector& inspector, const Event* cancellation, const WindowEntry& window,
                    const UiNode& field, const UiNode& value, String& text, String& problem) {
    Array<UiNode> nodes;
    String detail;
    if (!inspector.ReadTree(window.bundleName, window.windowId, nodes, detail)) {
        problem = "Cannot check the field after the operation. Check the field before retrying.";
        return false;
    }
    const Editor current = FindEditor(nodes, window.bundleName, window.windowId, InputMatch::Focus);
    WindowEntry focus;
    if (!FindFocusedWindow(inspector, cancellation, focus)) {
        problem = "Cannot confirm the keyboard focus after typing. Check the field before retrying.";
        return false;
    }
    if (!MatchesScope(focus, window.bundleName, window.windowId) || focus.processId != window.processId ||
        focus.displayId != window.displayId) {
        problem = DescribeFocusLoss(focus, "The typed text may be incomplete. Check the field before retrying.");
        return false;
    }
    if (!current.field || !SameInput(*current.field, field) || !SameInput(*current.value, value)) {
        problem = "The editor changed or lost focus. Check the field before retrying.";
        return false;
    }
    text = current.value->text;
    return true;
}

bool ConfirmInsertion(const String& before, const String& after, const String& input) {
    if (after.Length() != before.Length() + input.Length()) {
        return false;
    }
    // The cursor can be anywhere. Remove exactly one complete insertion,
    // leaving the original prefix and suffix intact.
    size_t prefix = 0;
    while (prefix < before.Length() && before[prefix] == after[prefix]) {
        ++prefix;
    }
    size_t suffix = 0;
    while (suffix < before.Length() && before[before.Length() - 1 - suffix] == after[after.Length() - 1 - suffix]) {
        ++suffix;
    }
    if (prefix + suffix < before.Length()) {
        return false;
    }
    const size_t start = after.IndexOf(input, before.Length() - suffix);
    return start != String::notFound && start <= prefix;
}

bool WriteEditor(const HdcClient& client, const String& serial, const UiInspector& inspector,
                 const WindowEntry& window, const UiNode& field, const UiNode& value,
                 const String& input, bool clearFirst, String& text, String& problem) {
    const bool replace = clearFirst || value.text.IsEmpty();
    if (clearFirst && !value.text.IsEmpty()) {
        // Paste into the selection directly. A failed select-all must never be
        // followed by a blind deletion or by typing into a replacement field.
        if (!SendTextStep(client, serial, "uitest uiInput keyEvent 2072 2017", problem) ||
            !ReadSameEditor(inspector, client.Cancellation(), window, field, value, text, problem)) {
            return false;
        }
        if (text != value.text) {
            problem = "The field changed while selecting its text. Nothing was typed.";
            return false;
        }
    }
    // HarmonyOS PC uses paste for non-ASCII text. Only use the extra character
    // when we can verify the whole result, including the end of the insertion.
    const bool useMarker = HasOnlyAscii(input);
    String marked = input + "\xE3\x80\x82";
    if (marked == value.text) {
        // A previous failed operation may have left the suffix in the field.
        // An unchanged value must never be mistaken for a confirmed paste.
        marked = input + "\xEF\xBC\x81";
    }
    const String command = String("uitest uiInput text ") + QuoteShellArgument(useMarker ? marked : input);
    if (!SendTextStep(client, serial, command, problem) ||
        !ReadSameEditor(inspector, client.Cancellation(), window, field, value, text, problem)) {
        return false;
    }
    // A length limit or input filter may have rejected the extra character.
    // Require the entire marked change, including the untouched text around
    // an insertion. Raw ASCII key events can leave an active IME composition.
    if (useMarker && (replace ? text == marked : ConfirmInsertion(value.text, text, marked))) {
        if (!SendTextStep(client, serial, "uitest uiInput keyEvent 2055", problem) ||
            !ReadSameEditor(inspector, client.Cancellation(), window, field, value, text, problem)) {
            return false;
        }
    }
    if (replace ? text != input : !ConfirmInsertion(value.text, text, input)) {
        problem = "The editor did not confirm the requested text. Check the field before retrying.";
        return false;
    }
    return true;
}

class UiActionTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "ui_action",
            "Use the user interface",
            "Clicks, types, swipes, scrolls and presses keys on a device. Target a control by text, contains, id or type, or a point in screen pixels. Use index to choose between matches. Pointer gestures must stay in one unobstructed window on the default display. For targeted text, select an editable control or a point inside it.",
            "{\"type\":\"object\",\"properties\":{"
            "\"action\":{\"type\":\"string\",\"enum\":[\"click\",\"doubleClick\",\"longClick\",\"rightClick\",\"hover\",\"scroll\",\"swipe\",\"drag\",\"text\",\"key\"],\"description\":\"rightClick, hover and scroll use a mouse and are for computers.\"},"
            "\"text\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":500,\"description\":\"Whole text of the control.\"},"
            "\"contains\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":500,\"description\":\"Part of the text, description or hint, ignoring case.\"},"
            "\"id\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":200,\"description\":\"Id of the control in the source code.\"},"
            "\"type\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":100,\"description\":\"Type of the control, for example Button.\"},"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Only windows of this bundle name.\"},"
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
            "\"device\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"required\":[\"action\"],\"additionalProperties\":false}");
        description.destructive = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        if (HasEmptyUiArgument(arguments)) {
            return ToolResult::Failure("Omit unused UI filters instead of supplying empty values.");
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
        if (hasIndex && !hasSelector) {
            return ToolResult::Failure("index requires a control selector.");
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
        HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        SystemLock reservation(DeviceLockName(serial));
        if (reservation.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the device for UI interaction. Check running jobs.");
        }
        const UiInspector inspector(client, serial);
        UiNode selectedField;
        UiNode selectedValue;
        bool targetControl = false;
        String controlDescription;
        String targetApp = app;
        int64_t targetWindow = windowId;
        if (hasSelector || (action == "text" && hasPoint)) {
            Array<UiNode> nodes;
            if (!inspector.ReadTree(app, windowId, nodes, problem)) {
                return ToolResult::Failure(problem);
            }
            if (nodes.IsEmpty()) {
                return ToolResult::Failure(DescribeEmptyTree(app, windowId));
            }
            const UiNode* selected = nullptr;
            if (hasSelector) {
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
                selected = &nodes[matches[static_cast<size_t>(index)]];
                const UiNode& node = *selected;
                if (node.bundleName.IsEmpty() || node.windowId <= 0 ||
                    (!app.IsEmpty() && app != node.bundleName) || (windowId > 0 && node.windowId != windowId)) {
                    return ToolResult::Failure("Cannot verify which window owns the selected control.");
                }
                if (node.area.left < INT32_MIN || node.area.top < INT32_MIN ||
                    node.area.right > INT32_MAX || node.area.bottom > INT32_MAX) {
                    return ToolResult::Failure("The selected control has invalid bounds.");
                }
                x = (node.area.left + node.area.right) / 2;
                y = (node.area.top + node.area.bottom) / 2;
                controlDescription = DescribeNode(node);
                targetApp = node.bundleName;
                targetWindow = node.windowId;
                targetControl = true;
            }
            if (action == "text") {
                const Editor editor = FindEditor(nodes, targetApp, targetWindow,
                    hasSelector ? InputMatch::Selector : InputMatch::Point, selected, x, y);
                if (!editor.field) {
                    return ToolResult::Failure("Cannot identify a unique editable field. Nothing was typed.");
                }
                selectedField = *editor.field;
                selectedValue = *editor.value;
                if (hasSelector && editor.field != editor.value && HasSize(selectedValue.area)) {
                    const UiArea& area = selectedValue.area;
                    if (area.left < 0 || area.top < 0 || area.right > INT32_MAX || area.bottom > INT32_MAX) {
                        return ToolResult::Failure("The editor has invalid bounds.");
                    }
                    x = (area.left + area.right) / 2;
                    y = (area.top + area.bottom) / 2;
                    if (HasSize(selectedField.area) && !Inside(selectedField.area, x, y)) {
                        return ToolResult::Failure("The search editor is outside its parent.");
                    }
                }
                targetApp = selectedField.bundleName;
                targetWindow = selectedField.windowId;
            }
        }
        const String pointText = String::Format("%lld %lld", static_cast<long long>(x), static_cast<long long>(y));
        const String pointCommand = String("uitest uiInput click ") + pointText;
        String command;
        bool usesUiInput = false;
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
            command.Append(" 2>&1; status=$?; echo; echo harmonyMcpMouseExit=$status");
        }
        // Both control selectors and explicit points become global device coordinates.
        const bool scoped = !app.IsEmpty() || windowId > 0;
        WindowEntry pointerWindow;
        if (hasTarget) {
            const bool gesture = action == "swipe" || action == "drag";
            if (!CheckPointerTarget(inspector, targetApp, targetWindow, hasSelector && action == "click",
                                    x, y, gesture ? toX : x, gesture ? toY : y, pointerWindow, problem)) {
                return ToolResult::Failure(action == "text" ? problem + " Nothing was typed." : problem);
            }
            targetApp = pointerWindow.bundleName;
            targetWindow = pointerWindow.windowId;
        } else if (scoped && action == "key") {
            WindowEntry focused;
            if (!FindFocusedWindow(inspector, context.cancellation, focused) || !MatchesScope(focused, app, windowId)) {
                return ToolResult::Failure("Cannot verify focus in the requested window. No action was sent.");
            }
        }
        WindowEntry startWindow;
        String fieldText;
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
            Array<UiNode> current;
            if (!inspector.ReadTree(app, windowId, current, problem)) {
                return ToolResult::Failure("Cannot verify the selected field. Nothing was typed.");
            }
            // Read focus after the potentially slow tree export, immediately before dispatch.
            if (!FindFocusedWindow(inspector, context.cancellation, startWindow)) {
                return ToolResult::Failure("Cannot verify keyboard focus. Nothing was typed.");
            }
            if (!MatchesScope(startWindow, targetApp, targetWindow) ||
                (hasTarget && (startWindow.displayId != pointerWindow.displayId ||
                               startWindow.processId != pointerWindow.processId))) {
                return ToolResult::Failure(DescribeFocusLoss(startWindow, "Nothing was typed. Answer or close this window, then try again."));
            }
            targetApp = startWindow.bundleName;
            targetWindow = startWindow.windowId;
            const Editor editor = FindEditor(current, targetApp, targetWindow, InputMatch::Focus);
            if (!editor.field) {
                return ToolResult::Failure("Cannot verify a unique focused editor. Nothing was typed.");
            }
            if (hasTarget && (!SameInput(*editor.field, selectedField) || !SameInput(*editor.value, selectedValue) ||
                (selectedField.identifier.IsEmpty() && editor.value->text != selectedValue.text))) {
                return ToolResult::Failure("The selected field changed or lost focus. Nothing was typed.");
            }
            if (hasSelector) {
                const Array<size_t> matches = FindNodes(current, selector);
                if ((!hasIndex && matches.Count() != 1) || static_cast<size_t>(index) >= matches.Count() ||
                    !editor.Contains(current[matches[static_cast<size_t>(index)]])) {
                    return ToolResult::Failure("The selected field changed or lost focus. Nothing was typed.");
                }
            }
            if (!WriteEditor(client, serial, inspector, startWindow, *editor.field, *editor.value,
                             inputText, clearFirst, fieldText, problem)) {
                return ToolResult::Failure(problem);
            }
        } else {
            const HdcOutcome outcome = client.Shell(serial, command, 30000);
            if (!outcome.succeeded) {
                return ToolResult::Failure(outcome.problem);
            }
            if (usesUiInput ? !CheckUiInputOutput(outcome.output, problem) : !CheckUiTestOutput(outcome.output, problem)) {
                return ToolResult::Failure(problem);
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
        if (action == "text") {
            data.SetText("fieldText", fieldText);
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
