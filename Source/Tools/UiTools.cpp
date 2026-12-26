#include "Tools/UiTools.h"

#include <math.h>
#include <windows.h>

#include "Adapters/AppClient.h"
#include "Adapters/HdcClient.h"
#include "Adapters/UiInspector.h"
#include "App/Configuration.h"
#include "Core/Base64.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

bool IsPresent(const JsonValue& arguments, const char* name) {
    return arguments.Find(String(name)) != nullptr;
}

// Empty and valid when the argument is missing or empty.
String ReadApp(const JsonValue& arguments) {
    return arguments.GetText(String("app"));
}

// The caller checks the schema, so a missing member gives 0.
int64_t ReadWindowId(const JsonValue& arguments) {
    return arguments.GetInteger(String("windowId"), 0);
}

bool IsShownNode(const UiNode& node, bool all) {
    if (all) {
        return true;
    }
    if (!HasSize(node.area)) {
        return false;
    }
    if (!node.text.IsEmpty() || !node.identifier.IsEmpty() || !node.description.IsEmpty() || !node.hint.IsEmpty()) {
        return true;
    }
    return node.clickable || node.longClickable || node.scrollable || node.checkable || node.focused || node.depth == 0;
}

// A kept node stays a kept ancestor until a node of its depth or a shallower one comes.
void RemoveKeptDepths(Array<size_t>& keptDepths, size_t depth) {
    Array<size_t> remaining;
    for (size_t i = 0; i < keptDepths.Count(); ++i) {
        if (keptDepths[i] < depth) {
            remaining.Push(keptDepths[i]);
        }
    }
    keptDepths = Move(remaining);
}

void AppendSpaces(String& text, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        text.AppendCharacter(' ');
    }
}

void AppendNodeLine(const UiNode& node, size_t indentation, String& line) {
    AppendSpaces(line, indentation * 2);
    line.Append(DescribeNode(node));
    if (node.depth == 0) {
        line.Append(" app=");
        line.Append(node.bundleName);
        line.Append(" window=");
        line.Append(String::FromInteger(node.windowId));
    }
}

bool IsShownWindow(const WindowEntry& window, bool all, const String& app, int64_t windowId) {
    if ((!app.IsEmpty() && app != window.bundleName) || (windowId != 0 && windowId != window.windowId)) {
        return false;
    }
    if (all) {
        return true;
    }
    const bool system = window.name.StartsWith("SCB") &&
        (window.bundleName.IsEmpty() || window.bundleName == "com.ohos.sceneboard");
    return window.layer >= 0 && HasSize(window.area) && (!system || !app.IsEmpty() || windowId != 0);
}

// Highest layer first, equal layers keep their order.
Array<size_t> OrderWindowsByLayer(const Array<WindowEntry>& windows, const Array<size_t>& shown) {
    Array<size_t> ordered;
    Array<bool> used;
    for (size_t i = 0; i < shown.Count(); ++i) {
        used.Push(false);
    }
    for (size_t step = 0; step < shown.Count(); ++step) {
        bool found = false;
        size_t best = 0;
        for (size_t i = 0; i < shown.Count(); ++i) {
            if (used[i]) {
                continue;
            }
            if (!found || windows[shown[i]].layer > windows[shown[best]].layer) {
                found = true;
                best = i;
            }
        }
        used[best] = true;
        ordered.Push(shown[best]);
    }
    return ordered;
}

JsonValue MakeAreaArray(int64_t left, int64_t top, int64_t right, int64_t bottom) {
    JsonValue area = JsonValue::NewArray();
    area.Push(JsonValue::FromInteger(left));
    area.Push(JsonValue::FromInteger(top));
    area.Push(JsonValue::FromInteger(right));
    area.Push(JsonValue::FromInteger(bottom));
    return area;
}

String ExtensionIgnoreCase(const String& path) {
    return ExtensionOf(path).ToLower();
}

double RoundToFourDecimals(double value) {
    return floor(value * 10000.0 + 0.5) / 10000.0;
}

class UiTreeTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "ui_tree",
            "Read the user interface",
            "Shows the controls on the screen with text, id, position and state, or lists the windows. Positions are screen pixels for ui_action.",
            "{\"type\":\"object\",\"properties\":{"
            "\"view\":{\"type\":\"string\",\"enum\":[\"controls\",\"windows\"],\"description\":\"Default controls.\"},"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Only windows of this bundle name.\"},"
            "\"windowId\":{\"type\":\"integer\",\"minimum\":1},"
            "\"all\":{\"type\":\"boolean\",\"description\":\"Also show layout containers and hidden windows. Default false.\"},"
            "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":3000,\"description\":\"Largest number of controls. Default 300.\"},"
            "\"device\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"additionalProperties\":false}");
        description.readOnly = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String view = arguments.GetText(String("view"), String("controls"));
        if (HasEmptyUiArgument(arguments)) {
            return ToolResult::Failure("Omit unused UI filters instead of supplying empty values.");
        }
        const String app = ReadApp(arguments);
        if (!app.IsEmpty() && !IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        const int64_t windowId = ReadWindowId(arguments);
        const bool all = arguments.GetBoolean(String("all"), false);
        const int64_t limit = arguments.GetInteger(String("limit"), 300);
        HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        const UiInspector inspector(client, serial);
        if (view == String("windows")) {
            Array<WindowEntry> windows;
            if (!inspector.ReadWindowsWithin(windows, problem, 0, true)) {
                return ToolResult::Failure(problem);
            }
            return ReadWindowsAnswer(serial, windows, app, windowId, all);
        }
        Array<UiNode> nodes;
        if (!inspector.ReadTree(app, windowId, nodes, problem)) {
            return ToolResult::Failure(problem);
        }
        // A successful export can contain only the unnamed root during first layout.
        // Keep retries local to ui_tree. Actions and disappearance checks have their own rules.
        if (nodes.IsEmpty()) {
            const uint64_t deadline = GetTickCount64() + 4500;
            for (int attempt = 0; attempt < 2 && nodes.IsEmpty(); ++attempt) {
                if (!PauseFor(context.cancellation, 300)) {
                    return ToolResult::Failure("The operation was cancelled.");
                }
                const uint64_t now = GetTickCount64();
                if (now >= deadline) {
                    break;
                }
                bool busy = false;
                if (!inspector.ReadTreeWithin(app, windowId, static_cast<uint32_t>(deadline - now), nodes, problem, busy, deadline)) {
                    return ToolResult::Failure(problem);
                }
            }
        }
        return ReadTreeAnswer(serial, app, windowId, all, limit, nodes);
    }

private:
    static ToolResult ReadTreeAnswer(const String& serial, const String& app, int64_t windowId, bool all, int64_t limit, const Array<UiNode>& nodes) {
        if (nodes.IsEmpty()) {
            return ToolResult::Failure(DescribeEmptyTree(app, windowId));
        }
        Array<String> lines;
        Array<size_t> keptDepths;
        size_t keptCount = 0;
        for (size_t i = 0; i < nodes.Count(); ++i) {
            const UiNode& node = nodes[i];
            RemoveKeptDepths(keptDepths, node.depth);
            if (!IsShownNode(node, all)) {
                continue;
            }
            ++keptCount;
            if (static_cast<int64_t>(lines.Count()) < limit) {
                String line;
                AppendNodeLine(node, keptDepths.Count(), line);
                lines.Push(Move(line));
            }
            keptDepths.Push(node.depth);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetInteger(String("controlCount"), static_cast<int64_t>(keptCount));
        data.Set(String("controls"), TextArrayToJson(lines));
        if (static_cast<int64_t>(lines.Count()) < static_cast<int64_t>(keptCount)) {
            data.SetBoolean(String("truncated"), true);
        }
        return ToolResult::SuccessWithData(data);
    }

    static ToolResult ReadWindowsAnswer(const String& serial, const Array<WindowEntry>& windows,
                                        const String& app, int64_t windowId, bool all) {
        Array<size_t> shown;
        for (size_t i = 0; i < windows.Count(); ++i) {
            if (IsShownWindow(windows[i], all, app, windowId)) {
                shown.Push(i);
            }
        }
        const Array<size_t> ordered = OrderWindowsByLayer(windows, shown);
        JsonValue list = JsonValue::NewArray();
        for (size_t i = 0; i < ordered.Count(); ++i) {
            const WindowEntry& window = windows[ordered[i]];
            JsonValue entry = JsonValue::NewObject();
            entry.SetInteger(String("windowId"), window.windowId);
            entry.SetText(String("name"), window.name);
            entry.SetText(String("app"), window.bundleName);
            entry.SetInteger(String("processId"), window.processId);
            entry.SetInteger(String("layer"), window.layer);
            entry.SetBoolean("rawFocused", window.focused);
            entry.SetBoolean("focused", window.focused && window.layer >= 0 && HasSize(window.area));
            entry.Set(String("area"), MakeAreaArray(window.area.left, window.area.top, window.area.right, window.area.bottom));
            list.Push(Move(entry));
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.Set(String("windows"), Move(list));
        return ToolResult::SuccessWithData(data);
    }
};

class UiScreenshotTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "ui_screenshot",
            "Take a screenshot",
            "Captures the screen or a visible window or area by cropping the display. System overlays may appear. Can also save it to a file.",
            "{\"type\":\"object\",\"properties\":{"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Only windows of this bundle name.\"},"
            "\"windowId\":{\"type\":\"integer\",\"minimum\":1},"
            "\"area\":{\"type\":\"array\",\"items\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":100000},\"minItems\":4,\"maxItems\":4,\"description\":\"[left, top, right, bottom] in screen pixels.\"},"
            "\"longestSide\":{\"type\":\"integer\",\"minimum\":100,\"maximum\":8000,\"description\":\"Scale the picture down to this size. Default 1400.\"},"
            "\"format\":{\"type\":\"string\",\"enum\":[\"jpeg\",\"png\"],\"description\":\"Default jpeg.\"},"
            "\"saveTo\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Also write the picture to this absolute path inside of an allowed project directory.\"},"
            "\"overwrite\":{\"type\":\"boolean\",\"description\":\"Replace an existing file. Default false.\"},"
            "\"device\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"additionalProperties\":false}");
        description.readOnly = false;
        description.destructive = true;  // overwrite=true can replace an existing file.
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        if (HasEmptyUiArgument(arguments)) {
            return ToolResult::Failure("Omit unused UI filters instead of supplying empty values.");
        }
        const String app = ReadApp(arguments);
        if (!app.IsEmpty() && !IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        const int64_t windowId = ReadWindowId(arguments);
        const JsonValue* areaValue = arguments.Find(String("area"));
        const bool hasArea = areaValue != nullptr;
        int64_t areaLeft = 0;
        int64_t areaTop = 0;
        int64_t areaRight = 0;
        int64_t areaBottom = 0;
        if (hasArea) {
            areaLeft = areaValue->ItemAt(0).AsInteger(0);
            areaTop = areaValue->ItemAt(1).AsInteger(0);
            areaRight = areaValue->ItemAt(2).AsInteger(0);
            areaBottom = areaValue->ItemAt(3).AsInteger(0);
        }
        int choiceCount = 0;
        if (!app.IsEmpty()) {
            ++choiceCount;
        }
        if (windowId != 0) {
            ++choiceCount;
        }
        if (hasArea) {
            ++choiceCount;
        }
        if (choiceCount > 1) {
            return ToolResult::Failure(String("Use only one of app, windowId and area."));
        }
        if (hasArea && !(areaRight > areaLeft && areaBottom > areaTop)) {
            return ToolResult::Failure(String("The area must be [left, top, right, bottom] with right > left and bottom > top."));
        }
        const String saveTo = arguments.GetText(String("saveTo"));
        const bool overwrite = arguments.GetBoolean(String("overwrite"), false);
        String resolvedPath;
        if (!saveTo.IsEmpty()) {
            String pathProblem;
            if (!context.configuration->CheckWritePath(saveTo, resolvedPath, pathProblem)) {
                return ToolResult::Failure(pathProblem);
            }
            if (DirectoryExists(resolvedPath)) {
                return ToolResult::Failure(String("saveTo must name a file: ") + resolvedPath);
            }
            if (FileExists(resolvedPath) && !overwrite) {
                return ToolResult::Failure(String("The file exists already; set overwrite to replace it: ") + resolvedPath);
            }
        }
        ImageFormat format = ImageFormat::Jpeg;
        const bool formatGiven = IsPresent(arguments, "format");
        if (formatGiven) {
            format = arguments.GetText(String("format")) == String("png") ? ImageFormat::Png : ImageFormat::Jpeg;
        } else if (!resolvedPath.IsEmpty() && ExtensionIgnoreCase(resolvedPath) == String(".png")) {
            format = ImageFormat::Png;
        }
        const uint32_t longestSide = static_cast<uint32_t>(arguments.GetInteger(String("longestSide"), 1400));
        if (!resolvedPath.IsEmpty()) {
            const String extension = ExtensionIgnoreCase(resolvedPath);
            const bool pngExtension = extension == String(".png");
            const bool jpegExtension = extension == String(".jpg") || extension == String(".jpeg");
            if ((format == ImageFormat::Png && !pngExtension) || (format == ImageFormat::Jpeg && !jpegExtension)) {
                return ToolResult::Failure(String("The extension of saveTo does not fit the format."));
            }
        }
        HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        CaptureChoice choice;
        choice.bundleName = app;
        choice.windowId = windowId;
        choice.area.left = areaLeft;
        choice.area.top = areaTop;
        choice.area.right = areaRight;
        choice.area.bottom = areaBottom;
        choice.image.longestSide = longestSide;
        choice.image.format = format;
        choice.image.quality = 85;
        const UiInspector inspector(client, serial);
        ImageResult result;
        if (!inspector.Capture(choice, result, problem)) {
            return ToolResult::Failure(problem);
        }
        if (!resolvedPath.IsEmpty()) {
            ProtectedOutputDirectory output;
            if (!output.Open(*context.configuration, ParentOf(resolvedPath), problem) ||
                !output.Write(resolvedPath, result.bytes, overwrite, problem)) {
                return ToolResult::Failure(problem);
            }
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        const int64_t shownLeft = result.area.left;
        const int64_t shownTop = result.area.top;
        data.Set(String("area"), MakeAreaArray(shownLeft, shownTop, shownLeft + result.area.width, shownTop + result.area.height));
        data.SetInteger(String("width"), static_cast<int64_t>(result.width));
        data.SetInteger(String("height"), static_cast<int64_t>(result.height));
        const double scale = result.width == 0
            ? 0.0
            : RoundToFourDecimals(static_cast<double>(result.area.width) / static_cast<double>(result.width));
        data.Set(String("scale"), JsonValue::FromDouble(scale));
        data.SetText(String("hint"), String("screen x = area[0] + picture x * scale, screen y = area[1] + picture y * scale"));
        if (!resolvedPath.IsEmpty()) {
            data.SetText(String("file"), resolvedPath);
        }
        ToolResult answer = ToolResult::SuccessWithData(data);
        answer.AddImage(EncodeBase64(result.bytes), String(ImageMimeType(format)));
        return answer;
    }
};

class UiWaitTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "ui_wait",
            "Wait for a control",
            "Waits until a control appears on the screen or disappears from it.",
            "{\"type\":\"object\",\"properties\":{"
            "\"text\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":500,\"description\":\"Whole text of the control.\"},"
            "\"contains\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":500,\"description\":\"Part of the text, description or hint, ignoring case.\"},"
            "\"id\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":200,\"description\":\"Id of the control in the source code.\"},"
            "\"type\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":100,\"description\":\"Type of the control, for example Button.\"},"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Only windows of this bundle name.\"},"
            "\"windowId\":{\"type\":\"integer\",\"minimum\":1},"
            "\"state\":{\"type\":\"string\",\"enum\":[\"appears\",\"disappears\"],\"description\":\"Default appears.\"},"
            "\"timeoutSeconds\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":50,\"description\":\"Default 15.\"},"
            "\"device\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"additionalProperties\":false}");
        description.readOnly = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        UiSelector selector;
        selector.text = arguments.GetText(String("text"));
        selector.containedText = arguments.GetText(String("contains"));
        selector.identifier = arguments.GetText(String("id"));
        selector.type = arguments.GetText(String("type"));
        if (!HasCondition(selector)) {
            return ToolResult::Failure(String("Give at least one of text, contains, id and type."));
        }
        if (HasEmptyUiArgument(arguments)) {
            return ToolResult::Failure("Omit unused UI filters instead of supplying empty values.");
        }
        const String app = ReadApp(arguments);
        if (!app.IsEmpty() && !IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        const int64_t windowId = ReadWindowId(arguments);
        const bool looksForDisappear = arguments.GetText(String("state"), String("appears")) == String("disappears");
        const uint32_t timeoutSeconds = static_cast<uint32_t>(arguments.GetInteger("timeoutSeconds", 15));
        const uint64_t start = GetTickCount64();
        const uint32_t timeoutMilliseconds = timeoutSeconds * 1000;
        HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectBoundDevice(arguments.GetText("device"), serial, problem, timeoutMilliseconds < 15000 ? timeoutMilliseconds : 15000)) {
            return ToolResult::Failure(problem);
        }
        const UiInspector inspector(client, serial);
        bool hasLooked = false;
        bool wasEmpty = false;
        while (true) {
            const uint64_t elapsed = GetTickCount64() - start;
            const uint32_t remaining = elapsed < timeoutMilliseconds ? static_cast<uint32_t>(timeoutMilliseconds - elapsed) : 0;
            Array<UiNode> nodes;
            bool busy = false;
            if (remaining > 0 && inspector.ReadTreeWithin(app, windowId, remaining, nodes, problem, busy, start + timeoutMilliseconds)) {
                if (GetTickCount64() - start > timeoutMilliseconds) {
                    return ToolResult::Failure("The control tree arrived after the timeout.");
                }
                hasLooked = true;
                wasEmpty = nodes.IsEmpty();
                const Array<size_t> found = FindNodes(nodes, selector);
                if (found.IsEmpty() == looksForDisappear) {
                    JsonValue data = JsonValue::NewObject();
                    data.SetText(String("device"), serial);
                    data.SetText(String("state"), looksForDisappear ? String("disappears") : String("appears"));
                    data.SetInteger(String("waitedMilliseconds"), static_cast<int64_t>(GetTickCount64() - start));
                    if (!looksForDisappear) {
                        Array<String> lines;
                        const size_t shownCount = found.Count() < 10 ? found.Count() : 10;
                        for (size_t i = 0; i < shownCount; ++i) {
                            lines.Push(DescribeNode(nodes[found[i]]));
                        }
                        data.Set(String("controls"), TextArrayToJson(lines));
                    }
                    return ToolResult::SuccessWithData(data);
                }
            } else if (remaining > 0 && !busy &&
                       (GetTickCount64() - start < timeoutMilliseconds || (context.cancellation && context.cancellation->IsSignaled()))) {
                return ToolResult::Failure(problem);
            }
            if (GetTickCount64() - start >= timeoutMilliseconds) {
                const char* unit = timeoutSeconds == 1 ? "second" : "seconds";
                if (!hasLooked) {
                    return ToolResult::Failure(String::Format("The control tree could not be read within %d %s. ",
                        static_cast<int>(timeoutSeconds), unit) + problem);
                }
                String message = String::Format("The control did not %s within %d %s.",
                    looksForDisappear ? "disappear" : "appear",
                    static_cast<int>(timeoutSeconds), unit);
                if (wasEmpty) {
                    message.Append(" ");
                    message.Append(DescribeEmptyTree(app, windowId));
                }
                return ToolResult::Failure(message);
            }
            const uint64_t spent = GetTickCount64() - start;
            const uint32_t rest = spent < timeoutMilliseconds ? timeoutMilliseconds - static_cast<uint32_t>(spent) : 0;
            if (!PauseFor(context.cancellation, rest < 400 ? rest : 400)) {
                return ToolResult::Failure(String("The operation was cancelled."));
            }
        }
    }
};

}  // namespace

OwnedPointer<Tool> CreateUiTreeTool() {
    return OwnedPointer<Tool>(new UiTreeTool());
}

OwnedPointer<Tool> CreateUiScreenshotTool() {
    return OwnedPointer<Tool>(new UiScreenshotTool());
}

OwnedPointer<Tool> CreateUiWaitTool() {
    return OwnedPointer<Tool>(new UiWaitTool());
}

}  // namespace HarmonyMcp
