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
const char* const busyMarker = "harmonyMcpBusy";
const char* const busyProblem = "The device is busy with another control tree export. Try again.";

const uint32_t usualTurnMilliseconds = 30000;
const uint64_t longestLeftoverMilliseconds = 10000;
const uint64_t leftoverRoundMilliseconds = 120;      // one pause and one look at the processes

String AttributeText(const JsonValue& attributes, const char* name) {
    const JsonValue* member = attributes.Find(String(name));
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

void CollectNodes(const JsonValue& item, const String& bundleName, size_t depth, Array<UiNode>& nodes) {
    if (!item.IsObject() || depth > maximumDepth) {
        return;
    }
    const JsonValue* attributes = item.Find(String("attributes"));
    if (attributes == nullptr || !attributes->IsObject()) {
        return;
    }
    const String type = AttributeText(*attributes, "type");
    const String ownBundleName = AttributeText(*attributes, "bundleName");
    const bool nameless = type.IsEmpty() && ownBundleName.IsEmpty() && depth == 0;
    const String inheritedName = ownBundleName.IsEmpty() ? bundleName : ownBundleName;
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
        int64_t windowId = 0;
        if (AttributeText(*attributes, "hostWindowId").ParseInteger(windowId)) {
            node.windowId = windowId;
        }
        ParseBounds(AttributeText(*attributes, "bounds"), node.area);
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
    const JsonValue* children = item.Find(String("children"));
    if (children == nullptr || !children->IsArray()) {
        return;
    }
    for (size_t i = 0; i < children->Count(); ++i) {
        CollectNodes(children->ItemAt(i), inheritedName, nameless ? depth : depth + 1, nodes);
    }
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
        CollectNodes(root, String(), 0, nodes);
        return true;
    }
    if (root.IsArray()) {
        for (size_t i = 0; i < root.Count(); ++i) {
            CollectNodes(root.ItemAt(i), String(), 0, nodes);
        }
        return true;
    }
    problem = String("The control tree of the device could not be read: the text is not a control tree");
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
    return String("The device shows no controls. Its screen may be off.");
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

Array<WindowEntry> ParseWindowList(const String& windowText, const String& processText) {
    Array<WindowEntry> windows;
    bool hasFocusLine = false;
    bool hasFocused = false;
    int64_t focusedId = 0;
    const Array<String> lines = windowText.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i];
        const size_t openIndex = line.IndexOf(String("["));
        if (openIndex == String::notFound) {
            const String trimmedLine = line.Trim();
            if (hasFocusLine || !trimmedLine.StartsWith(String("Focus window:"))) {
                continue;
            }
            const String focusText = trimmedLine.Substring(String("Focus window:").Length()).Trim();
            int64_t parsedId = 0;
            if (focusText.ParseInteger(parsedId)) {
                focusedId = parsedId;
                hasFocused = true;
                hasFocusLine = true;
            }
            continue;
        }
        const size_t closeIndex = line.IndexOf(String("]"), openIndex + 1);
        if (closeIndex == String::notFound) {
            continue;
        }
        const Array<String> fields = SplitFields(line.Substring(0, openIndex));
        if (fields.Count() < 9) {
            continue;
        }
        const size_t count = fields.Count();
        int64_t windowId = 0;
        int64_t processId = 0;
        int64_t displayId = 0;
        int64_t layer = 0;
        if (!fields[count - 6].ParseInteger(windowId) || !fields[count - 7].ParseInteger(processId)
            || !fields[count - 8].ParseInteger(displayId) || !fields[count - 2].ParseInteger(layer)) {
            continue;
        }
        const Array<String> boundsFields = SplitFields(line.Substring(openIndex + 1, closeIndex - openIndex - 1));
        if (boundsFields.Count() != 4) {
            continue;
        }
        int64_t x = 0;
        int64_t y = 0;
        int64_t width = 0;
        int64_t height = 0;
        if (!boundsFields[0].ParseInteger(x) || !boundsFields[1].ParseInteger(y)
            || !boundsFields[2].ParseInteger(width) || !boundsFields[3].ParseInteger(height)) {
            continue;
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

bool UiInspector::ReadTreeWithin(const String& bundleName, int64_t windowId, uint32_t turnMilliseconds, Array<UiNode>& nodes, String& problem, bool& busy) const {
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
        outcome = client.Shell(serial, command, 30000);
    }
    if (!outcome.succeeded) {
        problem = outcome.problem;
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
        problem = String("The device could not export its control tree: ") + (hasMarker ? before : outcome.output).Trim();
        return false;
    }
    return ParseUiTree(after.Trim(), nodes, problem);
}

bool UiInspector::ReadWindows(Array<WindowEntry>& windows, String& problem) const {
    windows.Clear();
    problem.Clear();
    const String command = String("hidumper -s WindowManagerService -a -a; echo harmonyMcpProcesses; ps -A -o PID,NAME");
    const HdcOutcome outcome = client.Shell(serial, command, 20000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    String before;
    String after;
    if (!SplitAtMarker(outcome.output, processMarker, before, after)) {
        problem = String("The device did not list its windows.");
        return false;
    }
    windows = ParseWindowList(before, after);
    if (windows.IsEmpty()) {
        problem = String("The device did not list its windows.");
        return false;
    }
    return true;
}

bool UiInspector::Capture(const CaptureChoice& choice, ImageResult& result, String& problem) const {
    result = ImageResult();
    problem.Clear();
    bool hasArea = false;
    UiArea area;
    int64_t displayId = 0;
    if (HasSize(choice.area)) {
        area = choice.area;
        hasArea = true;
    } else if (choice.windowId > 0 || !choice.bundleName.IsEmpty()) {
        Array<WindowEntry> windows;
        if (!ReadWindows(windows, problem)) {
            return false;
        }
        bool found = false;
        WindowEntry chosen;
        if (choice.windowId > 0) {
            for (size_t i = 0; i < windows.Count(); ++i) {
                if (windows[i].windowId == choice.windowId) {
                    chosen = windows[i];
                    found = true;
                    break;
                }
            }
            if (!found) {
                problem = String("The window ") + String::FromInteger(choice.windowId) + String(" does not exist.");
                return false;
            }
        } else {
            for (size_t i = 0; i < windows.Count(); ++i) {
                if (windows[i].bundleName != choice.bundleName || windows[i].layer < 0) {
                    continue;
                }
                if (!found || windows[i].layer > chosen.layer) {
                    chosen = windows[i];
                    found = true;
                }
            }
            if (!found) {
                problem = String("The app ") + choice.bundleName + String(" has no window on the screen.");
                return false;
            }
        }
        if (!HasSize(chosen.area)) {
            problem = String("The window is not shown.");
            return false;
        }
        area = chosen.area;
        hasArea = true;
        displayId = chosen.displayId;
    }
    String snapshotCommand = String("snapshot_display");
    if (displayId != 0) {
        snapshotCommand.Append(" -i ");
        snapshotCommand.Append(String::FromInteger(displayId));
    }
    const String command = String("file=/data/local/tmp/") + MakeUniqueName() + String(".jpeg; ") + snapshotCommand
        + String(" -f $file; echo harmonyMcpFile; base64 -w 0 $file; rm -f $file");
    const HdcOutcome outcome = client.Shell(serial, command, 30000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    String before;
    String after;
    const bool hasMarker = SplitAtMarker(outcome.output, fileMarker, before, after);
    if (!hasMarker || !before.Contains(String("success"))) {
        problem = String("The device could not take a screenshot: ") + (hasMarker ? before : outcome.output).Trim();
        return false;
    }
    String jpegBytes;
    if (!DecodeBase64(after, jpegBytes) || jpegBytes.IsEmpty()) {
        problem = String("The screenshot could not be read.");
        return false;
    }
    ImageRequest request = choice.image;
    request.area = ImageArea();
    if (hasArea) {
        request.area.left = static_cast<int32_t>(area.left);
        request.area.top = static_cast<int32_t>(area.top);
        request.area.width = static_cast<int32_t>(area.right - area.left);
        request.area.height = static_cast<int32_t>(area.bottom - area.top);
    }
    return ConvertImage(jpegBytes, request, result, problem);
}

}  // namespace HarmonyMcp
