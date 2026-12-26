#include "Adapters/UiInspector.h"

#include "Core/Base64.h"
#include "Core/Json.h"
#include "Core/Process.h"
#include "Core/SystemLock.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const size_t maximumDepth = 200;
const size_t shortTextLimit = 200;

const char* const fileMarker = "harmonyMcpFile";
const char* const processMarker = "harmonyMcpProcesses";
const char* const windowEndMarker = "harmonyMcpWindowsDone";
const char* const busyMarker = "harmonyMcpBusy";
const char* const busyProblem = "The device is busy with another control tree export. Try again.";

const uint32_t usualTurnMilliseconds = 30000;
const uint64_t longestLeftoverMilliseconds = 10000;
const uint64_t leftoverRoundMilliseconds = 120;      // one pause and one look at the processes

String AttributeText(const JsonValue& attributes, const char* name) {
    const JsonValue* member = attributes.Find(String(name));
    if (member && member->Kind() == JsonKind::Boolean) {
        return member->AsBoolean() ? String("true") : String("false");
    }
    if (member == nullptr || !member->IsText()) {
        return String();
    }
    return member->AsText();
}

bool ParseBounds(const String& text, UiArea& area) {
    area = UiArea();
    if (text.Length() < 2 || text[0] != '[' || text[text.Length() - 1] != ']') {
        return false;
    }
    const String inner = text.Substring(1, text.Length() - 2).Replace(String("]["), String(","));
    const Array<String> parts = inner.Split(',');
    if (parts.Count() != 4) {
        return false;
    }
    int64_t values[4] = {0, 0, 0, 0};
    for (size_t i = 0; i < 4; ++i) {
        if (!parts[i].Trim().ParseInteger(values[i])) {
            return false;
        }
    }
    area.left = values[0];
    area.top = values[1];
    area.right = values[2];
    area.bottom = values[3];
    return true;
}

bool CollectNodes(const JsonValue& item, const String& bundleName, int64_t parentWindow, size_t depth, Array<UiNode>& nodes) {
    if (!item.IsObject() || depth > maximumDepth) {
        return false;
    }
    const JsonValue* attributes = item.Find(String("attributes"));
    if (attributes == nullptr || !attributes->IsObject()) {
        return false;
    }
    const JsonValue* children = item.Find("children");
    const JsonValue* typeValue = attributes->Find("type");
    const JsonValue* bundle = attributes->Find("bundleName");
    if ((children && !children->IsArray()) || (typeValue && !typeValue->IsText()) || (bundle && !bundle->IsText())) {
        return false;
    }
    const char* const textKeys[] = {"id", "key", "text", "description", "hint"};
    for (const char* key : textKeys) {
        const JsonValue* field = attributes->Find(key);
        if (field && !field->IsText()) {
            return false;
        }
    }
    const char* const flags[] = {"enabled", "focused", "clickable", "longClickable", "scrollable", "checkable", "checked", "selected"};
    for (const char* key : flags) {
        const JsonValue* field = attributes->Find(key);
        if (field && field->Kind() != JsonKind::Boolean &&
            (!field->IsText() || (field->AsText() != "true" && field->AsText() != "false" && !field->AsText().IsEmpty()))) {
            return false;
        }
    }
    const String type = AttributeText(*attributes, "type");
    const String ownBundleName = AttributeText(*attributes, "bundleName");
    const bool nameless = type.IsEmpty() && ownBundleName.IsEmpty() && depth == 0;
    const String inheritedName = ownBundleName.IsEmpty() ? bundleName : ownBundleName;
    if (nameless && !children) {
        return false;
    }
    const JsonValue* host = attributes->Find("hostWindowId");
    if (host) {
        int64_t windowId = 0;
        if (host->IsInteger()) {
            windowId = host->AsInteger();
        } else if (!host->IsText() || (!host->AsText().IsEmpty() && !host->AsText().ParseInteger(windowId))) {
            return false;
        }
        if (windowId > 0) {
            parentWindow = windowId;
        }
    }
    if (!nameless) {
        UiNode node;
        node.type = type;
        node.text = AttributeText(*attributes, "text");
        node.description = AttributeText(*attributes, "description");
        node.hint = AttributeText(*attributes, "hint");
        node.identifier = AttributeText(*attributes, "id");
        if (node.identifier.IsEmpty()) {
            node.identifier = AttributeText(*attributes, "key");
        }
        node.bundleName = inheritedName;
        node.windowId = parentWindow;
        const JsonValue* bounds = attributes->Find("bounds");
        if (bounds && (!bounds->IsText() || (!bounds->AsText().IsEmpty() && !ParseBounds(bounds->AsText(), node.area)))) {
            return false;
        }
        node.depth = depth;
        node.clickable = AttributeText(*attributes, "clickable") == String("true");
        node.longClickable = AttributeText(*attributes, "longClickable") == String("true");
        node.scrollable = AttributeText(*attributes, "scrollable") == String("true");
        node.checkable = AttributeText(*attributes, "checkable") == String("true");
        node.checked = AttributeText(*attributes, "checked") == String("true");
        node.selected = AttributeText(*attributes, "selected") == String("true");
        node.focused = AttributeText(*attributes, "focused") == String("true");
        node.enabled = AttributeText(*attributes, "enabled") != String("false");
        nodes.Push(node);
    }
    for (size_t i = 0; children && i < children->Count(); ++i) {
        if (!CollectNodes(children->ItemAt(i), inheritedName, parentWindow, nameless ? depth : depth + 1, nodes)) {
            return false;
        }
    }
    return true;
}

String ShortText(const String& text) {
    String cleaned;
    for (size_t i = 0; i < text.Length(); ++i) {
        const char character = text[i];
        if (character == '\r') {
            continue;
        }
        cleaned.AppendCharacter(character == '\n' ? ' ' : character);
    }
    if (cleaned.Length() <= shortTextLimit) {
        return cleaned;
    }
    size_t cut = shortTextLimit;
    // Never cut inside a UTF-8 character.
    while (cut > 0 && (static_cast<unsigned char>(cleaned[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    String result = cleaned.Substring(0, cut);
    result.Append("...");
    return result;
}

Array<String> SplitFields(const String& text) {
    Array<String> fields;
    String current;
    for (size_t i = 0; i < text.Length(); ++i) {
        const char character = text[i];
        if (character == ' ' || character == '\t') {
            if (!current.IsEmpty()) {
                fields.Push(current);
                current.Clear();
            }
            continue;
        }
        current.AppendCharacter(character);
    }
    if (!current.IsEmpty()) {
        fields.Push(current);
    }
    return fields;
}

bool SplitAtMarker(const String& output, const char* marker, String& before, String& after) {
    const size_t position = output.IndexOf(String(marker));
    if (position == String::notFound) {
        return false;
    }
    const size_t markerLength = String(marker).Length();
    before = output.Substring(0, position);
    after = output.Substring(position + markerLength);
    return true;
}

// A window name can contain a marker. Require each separator on its own line
// and the final success marker after both the window and process commands.
bool SplitWindowOutput(const String& output, String& windows, String& processes) {
    bool readingProcesses = false;
    bool finished = false;
    for (const String& line : output.SplitLines()) {
        if (line.IsEmpty()) {
            continue;
        }
        if (finished) {
            return false;
        }
        if (line == processMarker) {
            if (readingProcesses) {
                return false;
            }
            readingProcesses = true;
        } else if (line == windowEndMarker) {
            if (!readingProcesses) {
                return false;
            }
            finished = true;
        } else {
            String& part = readingProcesses ? processes : windows;
            part.Append(line);
            part.AppendCharacter('\n');
        }
    }
    return finished && !processes.IsEmpty();
}

}  // namespace

bool HasSize(const UiArea& area) noexcept {
    return area.right > area.left && area.bottom > area.top;
}

bool ParseUiTree(const String& jsonText, Array<UiNode>& nodes, String& problem) {
    nodes.Clear();
    problem.Clear();
    JsonValue root;
    JsonParseError error;
    if (!ParseJson(jsonText, root, error)) {
        problem = String("The control tree of the device could not be read: ") + error.message;
        return false;
    }
    if (root.IsObject()) {
        if (CollectNodes(root, String(), 0, 0, nodes)) {
            return true;
        }
    } else if (root.IsArray()) {
        size_t i = 0;
        for (; i < root.Count(); ++i) {
            if (!CollectNodes(root.ItemAt(i), String(), 0, 0, nodes)) {
                break;
            }
        }
        if (i == root.Count()) {
            return true;
        }
    }
    nodes.Clear();
    problem = "The control tree of the device could not be read: incomplete or malformed tree.";
    return false;
}

bool HasEmptyUiArgument(const JsonValue& arguments) {
    const char* keys[] = {"app", "device", "id", "type", "text", "contains"};
    for (const char* key : keys) {
        if (arguments.Find(key) && arguments.GetText(key).Trim().IsEmpty()) {
            return true;
        }
    }
    return false;
}

bool HasCondition(const UiSelector& selector) noexcept {
    return !selector.text.IsEmpty() || !selector.containedText.IsEmpty() || !selector.identifier.IsEmpty() || !selector.type.IsEmpty();
}

Array<size_t> FindNodes(const Array<UiNode>& nodes, const UiSelector& selector) {
    Array<size_t> result;
    if (!HasCondition(selector)) {
        return result;
    }
    const String wantedContained = selector.containedText.ToLower();
    for (size_t i = 0; i < nodes.Count(); ++i) {
        const UiNode& node = nodes[i];
        if (!HasSize(node.area)) {
            continue;
        }
        if (!selector.text.IsEmpty() && node.text != selector.text) {
            continue;
        }
        if (!selector.containedText.IsEmpty()) {
            const bool matched = node.text.ToLower().Contains(wantedContained)
                || node.description.ToLower().Contains(wantedContained)
                || node.hint.ToLower().Contains(wantedContained);
            if (!matched) {
                continue;
            }
        }
        if (!selector.identifier.IsEmpty() && node.identifier != selector.identifier) {
            continue;
        }
        if (!selector.type.IsEmpty() && !node.type.EqualsIgnoreCase(selector.type)) {
            continue;
        }
        result.Push(i);
    }
    return result;
}

String DescribeEmptyTree(const String& bundleName, int64_t windowId) {
    if (!bundleName.IsEmpty() || windowId != 0) {
        return String("This window is not on the screen or is covered by a dialog. Use view=windows to see the windows, or call ui_tree without app and windowId.");
    }
    return String("The device shows no controls. The UI may still be starting or the screen may be locked. "
                  "Check window_list and ui_screenshot for a first-launch dialog before retrying.");
}

String DescribeNode(const UiNode& node) {
    String description = node.type.IsEmpty() ? String("Node") : node.type;
    if (!node.text.IsEmpty()) {
        description.Append(" \"");
        description.Append(ShortText(node.text));
        description.Append("\"");
    }
    if (!node.identifier.IsEmpty()) {
        description.Append(" id=");
        description.Append(node.identifier);
    }
    if (!node.description.IsEmpty()) {
        description.Append(" description=\"");
        description.Append(ShortText(node.description));
        description.Append("\"");
    }
    if (!node.hint.IsEmpty()) {
        description.Append(" hint=\"");
        description.Append(ShortText(node.hint));
        description.Append("\"");
    }
    description.Append(String::Format(" [%lld,%lld][%lld,%lld]",
        static_cast<long long>(node.area.left),
        static_cast<long long>(node.area.top),
        static_cast<long long>(node.area.right),
        static_cast<long long>(node.area.bottom)));
    if (node.clickable) {
        description.Append(" clickable");
    }
    if (node.longClickable) {
        description.Append(" longClickable");
    }
    if (node.scrollable) {
        description.Append(" scrollable");
    }
    if (node.checkable) {
        description.Append(" checkable");
    }
    if (node.checked) {
        description.Append(" checked");
    }
    if (node.selected) {
        description.Append(" selected");
    }
    if (node.focused) {
        description.Append(" focused");
    }
    if (!node.enabled) {
        description.Append(" disabled");
    }
    return description;
}

Array<WindowEntry> ParseWindowList(const String& windowText, const String& processText, bool requireComplete, bool* countMatches) {
    if (countMatches) {
        *countMatches = false;
    }
    Array<WindowEntry> windows;
    bool hasFocusLine = false;
    bool hasFocused = false;
    int64_t focusedId = 0;
    Array<int64_t> focusDisplays;
    Array<int64_t> focusIds;
    int64_t expectedCount = -1;
    const String countLabel("Total window num:");
    const Array<String> lines = windowText.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i];
        const String trimmedLine = line.Trim();
        if (requireComplete && trimmedLine.StartsWith("DisplayId:") && trimmedLine.Contains("WindowId:")) {
            const Array<String> focus = SplitFields(trimmedLine);
            int64_t display = 0;
            int64_t id = 0;
            if (focus.Count() != 4 || focus[2] != "WindowId:" ||
                !focus[1].ParseInteger(display) || !focus[3].ParseInteger(id)) {
                return {};
            }
            for (size_t j = 0; j < focusDisplays.Count(); ++j) {
                if (focusDisplays[j] == display && focusIds[j] != id) {
                    return {};
                }
            }
            focusDisplays.Push(display);
            focusIds.Push(id);
            continue;
        }
        if (trimmedLine.IsEmpty() || trimmedLine.StartsWith("----") ||
            (trimmedLine.StartsWith("WindowName") && trimmedLine.Contains("DisplayId") && trimmedLine.Contains("WinId")) ||
            trimmedLine.StartsWith("All Focus window:") || trimmedLine.StartsWith("Highlighted windows:") ||
            trimmedLine.StartsWith("SingleHand: X[") || (trimmedLine.StartsWith("DisplayId:") && trimmedLine.Contains("WindowId:"))) {
            continue;
        }
        if (requireComplete && trimmedLine.StartsWith(countLabel)) {
            if (expectedCount >= 0 || !trimmedLine.Substring(countLabel.Length()).Trim().ParseInteger(expectedCount) ||
                expectedCount < 0) {
                return {};
            }
            continue;
        }
        const size_t openIndex = line.IndexOf(String("["));
        if (openIndex == String::notFound) {
            if (!trimmedLine.StartsWith("Focus window:")) {
                // An unrecognized line could be a window row without its bounds.
                if (requireComplete) {
                    return {};
                }
                continue;
            }
            if (hasFocusLine && !requireComplete) {
                continue;
            }
            const String focusText = trimmedLine.Substring(String("Focus window:").Length()).Trim();
            int64_t parsedId = 0;
            if (focusText.ParseInteger(parsedId)) {
                if (hasFocusLine && focusedId != parsedId) {
                    return {};
                }
                focusedId = parsedId;
                hasFocused = true;
                hasFocusLine = true;
            } else if (requireComplete) {
                return {};
            }
            continue;
        }
        const Array<String> fields = SplitFields(line.Substring(0, openIndex));
        if (fields.Count() < 9) {
            if (requireComplete) {
                return {};
            }
            continue;
        }
        const size_t count = fields.Count();
        int64_t windowId = 0;
        int64_t processId = 0;
        int64_t displayId = 0;
        int64_t layer = 0;
        if (!fields[count - 6].ParseInteger(windowId) || !fields[count - 7].ParseInteger(processId)
            || !fields[count - 8].ParseInteger(displayId) || !fields[count - 2].ParseInteger(layer)) {
            if (requireComplete) {
                return {};
            }
            continue;
        }
        const size_t closeIndex = line.IndexOf(String("]"), openIndex + 1);
        const Array<String> boundsFields = SplitFields(line.Substring(openIndex + 1, closeIndex - openIndex - 1));
        int64_t x = 0;
        int64_t y = 0;
        int64_t width = 0;
        int64_t height = 0;
        // Reject malformed coordinates before forming right/bottom or applying a tolerance.
        if (closeIndex == String::notFound || boundsFields.Count() != 4 ||
            !boundsFields[0].ParseInteger(x) || !boundsFields[1].ParseInteger(y) ||
            !boundsFields[2].ParseInteger(width) || !boundsFields[3].ParseInteger(height) ||
            x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX ||
            width < 0 || width > INT32_MAX || height < 0 || height > INT32_MAX) {
            if (requireComplete) {
                return {};
            }
            continue;
        }
        if (requireComplete) {
            for (const WindowEntry& known : windows) {
                if (known.displayId == displayId && known.windowId == windowId) {
                    return {};
                }
            }
        }
        WindowEntry entry;
        const size_t nameEnd = count - 8;
        for (size_t j = 0; j < nameEnd; ++j) {
            if (j > 0) {
                entry.name.AppendCharacter(' ');
            }
            entry.name.Append(fields[j]);
        }
        entry.windowId = windowId;
        entry.processId = processId;
        entry.displayId = displayId;
        entry.layer = layer;
        entry.area.left = x;
        entry.area.top = y;
        entry.area.right = x + width;
        entry.area.bottom = y + height;
        windows.Push(entry);
    }
    const int64_t count = static_cast<int64_t>(windows.Count());
    if (requireComplete && ((expectedCount >= 0 && expectedCount < count) ||
        (expectedCount != count && !countMatches))) {
        return {};
    }
    if (countMatches) {
        *countMatches = expectedCount == count;
    }
    if (requireComplete && hasFocused) {
        bool matched = false;
        for (const WindowEntry& window : windows) {
            if (window.windowId != focusedId) {
                continue;
            }
            if (matched) {
                return {};
            }
            matched = true;
            for (size_t j = 0; j < focusDisplays.Count(); ++j) {
                if (window.displayId == focusDisplays[j] && focusIds[j] != focusedId) {
                    return {};
                }
            }
        }
    }
    const Array<String> processLines = processText.SplitLines();
    Array<int64_t> processIds;
    Array<String> processNames;
    for (size_t i = 0; i < processLines.Count(); ++i) {
        const Array<String> fields = SplitFields(processLines[i]);
        if (fields.Count() < 2) {
            continue;
        }
        int64_t parsedId = 0;
        if (!fields[0].ParseInteger(parsedId)) {
            continue;
        }
        String name = fields[1];
        const size_t colonIndex = name.IndexOf(String(":"));
        if (colonIndex != String::notFound) {
            name = name.Substring(0, colonIndex);
        }
        processIds.Push(parsedId);
        processNames.Push(name);
    }
    for (size_t i = 0; i < windows.Count(); ++i) {
        for (size_t j = 0; j < processIds.Count(); ++j) {
            if (processIds[j] == windows[i].processId) {
                windows[i].bundleName = processNames[j];
                break;
            }
        }
        windows[i].focused = hasFocused && windows[i].windowId == focusedId;
    }
    return windows;
}

String UiTreeLockName(const String& deviceSerial) {
    return String("HarmonyMcp-UiTree-") + deviceSerial;
}

UiInspector::UiInspector(const HdcClient& hdcClient, const String& deviceSerial)
    : client(hdcClient), serial(deviceSerial) {
}

bool UiInspector::ReadTree(const String& bundleName, int64_t windowId, Array<UiNode>& nodes, String& problem) const {
    bool busy = false;
    return ReadTreeWithin(bundleName, windowId, usualTurnMilliseconds, nodes, problem, busy);
}

bool UiInspector::ReadTreeWithin(const String& bundleName, int64_t windowId, uint32_t turnMilliseconds, Array<UiNode>& nodes,
                                 String& problem, bool& busy, uint64_t deadline) const {
    nodes.Clear();
    problem.Clear();
    busy = false;
    String options;
    if (!bundleName.IsEmpty()) {
        options.Append(" -b ");
        options.Append(QuoteShellArgument(bundleName));
    }
    if (windowId > 0) {
        options.Append(" -w ");
        options.Append(String::FromInteger(windowId));
    }
    HdcOutcome outcome;
    {
        const uint64_t start = GetTickCount64();
        SystemLock turn(UiTreeLockName(serial));
        const LockOutcome lockOutcome = turn.Lock(turnMilliseconds, client.Cancellation());
        if (lockOutcome == LockOutcome::Cancelled) {
            problem = String("The operation was cancelled.");
            return false;
        }
        if (lockOutcome == LockOutcome::TimedOut) {
            busy = true;
            problem = String(busyProblem);
            return false;
        }
        if (lockOutcome == LockOutcome::Failed) {
            problem = String("The control tree export could not be reserved: ") + DescribeSystemError(turn.SystemError());
            return false;
        }
        const uint64_t waitedMilliseconds = GetTickCount64() - start;
        uint64_t leftoverMilliseconds = waitedMilliseconds < turnMilliseconds ? turnMilliseconds - waitedMilliseconds : 0;
        if (leftoverMilliseconds > longestLeftoverMilliseconds) {
            leftoverMilliseconds = longestLeftoverMilliseconds;
        }
        // An export goes on for a moment on the device after its hdc was ended. A new one would hang beside it.
        const String command = String("i=0; while ps -A -o ARGS | grep -q '^uitest dumpLayout'; do if [ $i -ge ")
            + String::FromInteger(static_cast<int64_t>(leftoverMilliseconds / leftoverRoundMilliseconds))
            + String(" ]; then echo ") + String(busyMarker) + String("; exit; fi; i=$((i+1)); sleep 0.1; done; ")
            + String("file=/data/local/tmp/") + MakeUniqueName()
            + String(".json; uitest dumpLayout") + options
            + String(" -p $file; echo harmonyMcpFile; cat $file; rm -f $file");
        const uint64_t now = GetTickCount64();
        if (deadline != 0 && now >= deadline) {
            busy = true;
            problem = busyProblem;
            return false;
        }
        const uint32_t budget = deadline != 0 && deadline - now < 30000
            ? static_cast<uint32_t>(deadline - now) : 30000;
        outcome = client.Shell(serial, command, budget);
    }
    if (!outcome.succeeded) {
        problem = "The device control tree query failed.";
        return false;
    }
    if (outcome.output.Trim() == String(busyMarker)) {
        busy = true;
        problem = String(busyProblem);
        return false;
    }
    String before;
    String after;
    const bool hasMarker = SplitAtMarker(outcome.output, fileMarker, before, after);
    if (!hasMarker || !before.Contains(String("DumpLayout saved"))) {
        problem = "The device could not export its control tree.";
        return false;
    }
    if (!ParseUiTree(after.Trim(), nodes, problem)) {
        return false;
    }
    if (!bundleName.IsEmpty() || windowId > 0) {
        // dumpLayout can include additional windows. Filter before descriptions,
        // selector counts, focus checks and disappearance tests share this tree.
        Array<UiNode> scoped;
        for (UiNode& node : nodes) {
            if ((!bundleName.IsEmpty() && !node.bundleName.IsEmpty() && node.bundleName != bundleName) ||
                (windowId > 0 && node.windowId > 0 && node.windowId != windowId)) {
                continue;
            }
            if ((!bundleName.IsEmpty() && node.bundleName.IsEmpty()) || (windowId > 0 && node.windowId <= 0)) {
                nodes.Clear();
                problem = "Cannot verify the owner of a control in the exported tree.";
                return false;
            }
            scoped.Push(Move(node));
        }
        nodes = Move(scoped);
    }
    return true;
}

bool UiInspector::ReadWindows(Array<WindowEntry>& windows, String& problem) const {
    return ReadWindowsWithin(windows, problem, 0);
}

bool UiInspector::ReadWindowsWithin(Array<WindowEntry>& windows, String& problem, uint64_t deadline, bool requireComplete,
                                    bool* countMatches, bool* deadlineReached) const {
    if (deadlineReached) {
        *deadlineReached = false;
    }
    windows.Clear();
    problem.Clear();
    if (countMatches) {
        *countMatches = false;
    }
    const uint64_t now = GetTickCount64();
    if (deadline != 0 && now >= deadline) {
        if (deadlineReached) {
            *deadlineReached = true;
        }
        problem = "Timed out reading device windows.";
        return false;
    }
    const uint32_t budget = deadline != 0 && deadline - now < 20000
        ? static_cast<uint32_t>(deadline - now) : 20000;
    const String command("hidumper -s WindowManagerService -a -a && echo && echo harmonyMcpProcesses"
                         " && ps -A -o PID,NAME && echo && echo harmonyMcpWindowsDone");
    const HdcOutcome outcome = client.Shell(serial, command, budget);
    if (!outcome.succeeded) {
        if (deadlineReached && outcome.timedOut && deadline != 0 && deadline - now <= 20000) {
            *deadlineReached = true;
        }
        problem = outcome.timedOut ? "Timed out reading device windows." : "The window and process query failed.";
        return false;
    }
    String before;
    String after;
    if (!SplitWindowOutput(outcome.output, before, after)) {
        problem = "The device did not complete the window and process queries.";
        return false;
    }
    windows = ParseWindowList(before, after, requireComplete, countMatches);
    if (windows.IsEmpty()) {
        problem = requireComplete ? "The device did not return a complete window list." : "The device did not list its windows.";
        return false;
    }
    return true;
}

bool IsSceneBoardSurface(const WindowEntry& entry) {
    // On HarmonyOS PC these non-focused compositor surfaces cover the whole
    // display in the window table, even while a foreground app is unobscured.
    // ARK_APP_SUBWINDOW_En can host a dialog while the underlying app retains focus.
    return entry.bundleName == "com.ohos.sceneboard" && !entry.focused &&
        (entry.name.StartsWith("SCBCompanionView") || entry.name.StartsWith("SCBFormCenter") ||
         entry.name.StartsWith("SCBGestureBack"));
}

namespace {

bool SnapshotMatchesDisplay(const String& status, int64_t expected) {
    if (status == "success") {
        return expected == 0;
    }
    if (!status.StartsWith("success:")) {
        return false;
    }
    const String lower = status.ToLower();
    const size_t label = lower.IndexOf("display");
    if (label == String::notFound) {
        return expected == 0;
    }
    String suffix = lower.Substring(label + String("display").Length()).Trim();
    if (suffix.StartsWith("id")) {
        suffix = suffix.Substring(2).Trim();
    }
    if (suffix.StartsWith(":") || suffix.StartsWith("=")) {
        suffix = suffix.Substring(1).Trim();
    }
    size_t end = 0;
    while (end < suffix.Length() && suffix[end] >= '0' && suffix[end] <= '9') {
        ++end;
    }
    int64_t actual = 0;
    return suffix.Substring(0, end).ParseInteger(actual) && actual == expected;
}

}  // namespace

bool UiInspector::ReadCaptureWindow(const CaptureChoice& choice, WindowEntry& selected, String& problem,
                                    uint64_t deadline, bool* missing) const {
    if (missing) {
        *missing = false;
    }
    Array<WindowEntry> windows;
    bool countMatches = false;
    if (!ReadWindowsWithin(windows, problem, deadline, true, &countMatches)) {
        return false;
    }
    const WindowEntry* target = nullptr;
    bool ambiguous = false;
    for (const WindowEntry& entry : windows) {
        if (choice.windowId > 0) {
            if (entry.windowId != choice.windowId) {
                continue;
            }
            ambiguous = target != nullptr;
            target = &entry;
        } else if (entry.bundleName == choice.bundleName && entry.layer >= 0) {
            if (!target || entry.layer > target->layer) {
                target = &entry;
                ambiguous = false;
            } else if (entry.layer == target->layer) {
                ambiguous = true;
            }
        }
    }
    if (!target) {
        if (missing) {
            *missing = countMatches;
        }
        problem = choice.windowId > 0
            ? String("The window ") + String::FromInteger(choice.windowId) + String(" does not exist.")
            : String("The app ") + choice.bundleName + String(" has no window on the screen.");
        return false;
    }
    if (ambiguous || target->windowId <= 0 || target->processId <= 0 || target->displayId < 0 || target->bundleName.IsEmpty()) {
        problem = "Cannot verify the identity of the requested window.";
        return false;
    }
    if (IsSceneBoardSurface(*target) ||
        (target->bundleName == "com.ohos.sceneboard" && target->name == "ARK_APP_SUBWINDOW_En")) {
        problem = "The selected system surface has no isolated picture.";
        return false;
    }
    if (target->layer < 0 || !HasSize(target->area)) {
        problem = "The window is not shown.";
        return false;
    }
    if (!countMatches && !target->focused) {
        problem = "The system window count differs from the reported rows. Focus the requested window first.";
        return false;
    }
    // snapshot_display captures the composed display. Reject other windows
    // that could put their pixels inside the requested crop.
    for (const WindowEntry& other : windows) {
        if (&other == target || other.displayId != target->displayId || other.layer < target->layer ||
            !HasSize(other.area) || IsSceneBoardSurface(other)) {
            continue;
        }
        if (other.area.left < target->area.right && other.area.right > target->area.left &&
            other.area.top < target->area.bottom && other.area.bottom > target->area.top) {
            problem = "Another window may cover the requested window. Bring it to the front and try again.";
            return false;
        }
    }
    selected = *target;
    return true;
}

bool UiInspector::Capture(const CaptureChoice& choice, ImageResult& result, String& problem, uint32_t snapshotTimeoutMs, bool* captureTimedOut) const {
    if (captureTimedOut) {
        *captureTimedOut = false;
    }
    result = ImageResult();
    problem.Clear();
    UiArea area = choice.area;
    WindowEntry selected;
    const bool byWindow = choice.windowId > 0 || !choice.bundleName.IsEmpty();
    if (byWindow) {
        if (!ReadCaptureWindow(choice, selected, problem)) {
            return false;
        }
        area = selected.area;
    }
    const int64_t displayId = selected.displayId;
    String snapshotCommand = String("snapshot_display");
    if (displayId != 0) {
        snapshotCommand.Append(" -i ");
        snapshotCommand.Append(String::FromInteger(displayId));
    }
    const String command = String("file=/data/local/tmp/") + MakeUniqueName() + String(".jpeg; ") + snapshotCommand
        + String(" -f $file && echo && echo harmonyMcpFile && base64 -w 0 $file; rm -f $file");
    const HdcOutcome outcome = client.Shell(serial, command, snapshotTimeoutMs);
    if (!outcome.succeeded) {
        // HDC can include stdout or stderr in its error. Both may contain the uncropped screenshot.
        if (outcome.timedOut) {
            if (captureTimedOut) {
                *captureTimedOut = true;
            }
            problem = String::Format("hdc did not answer within %u ms.", static_cast<unsigned int>(snapshotTimeoutMs));
        } else if (outcome.problem == "The operation was cancelled.") {
            problem = "The operation was cancelled.";
        } else {
            problem = "The screenshot command failed. Check the device connection and capture permissions.";
        }
        return false;
    }
    String before;
    String after;
    const bool hasMarker = SplitAtMarker(outcome.output, fileMarker, before, after) &&
        before.EndsWith("\n") && (after.StartsWith("\n") || after.StartsWith("\r\n"));
    const String header = before.Trim();
    const size_t lastLine = header.LastIndexOf('\n');
    const String status = lastLine == String::notFound ? header : header.Substring(lastLine + 1).Trim();
    if (!hasMarker || !SnapshotMatchesDisplay(status, displayId)) {
        problem = "The device could not take a screenshot.";
        return false;
    }
    if (byWindow) {
        WindowEntry current;
        if (!ReadCaptureWindow(choice, current, problem)) {
            return false;
        }
        if (current.windowId != selected.windowId || current.processId != selected.processId ||
            current.displayId != selected.displayId || current.bundleName != selected.bundleName ||
            current.name != selected.name || current.area.left != area.left || current.area.top != area.top ||
            current.area.right != area.right || current.area.bottom != area.bottom) {
            problem = "The target window changed during capture. The picture was discarded.";
            return false;
        }
    }
    String jpegBytes;
    if (!DecodeBase64(after, jpegBytes) || jpegBytes.IsEmpty()) {
        problem = String("The screenshot could not be read.");
        return false;
    }
    ImageRequest request = choice.image;
    request.area = ImageArea();
    if (HasSize(area)) {
        request.area.left = static_cast<int32_t>(area.left);
        request.area.top = static_cast<int32_t>(area.top);
        request.area.width = static_cast<int32_t>(area.right - area.left);
        request.area.height = static_cast<int32_t>(area.bottom - area.top);
    }
    return ConvertImage(jpegBytes, request, result, problem);
}

}  // namespace HarmonyMcp
