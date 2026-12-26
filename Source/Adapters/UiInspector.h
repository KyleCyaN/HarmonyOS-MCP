#pragma once

#include "Adapters/HdcClient.h"
#include "Core/Array.h"
#include "Core/Image.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct UiArea {
    int64_t left = 0;
    int64_t top = 0;
    int64_t right = 0;
    int64_t bottom = 0;
};

struct UiNode {
    String type;                        // for example "Button"
    String text;
    String identifier;                  // the id set in the source code
    String description;
    String hint;
    String bundleName;                  // inherited from the root of the window
    int64_t windowId = 0;
    UiArea area;                        // screen pixels
    size_t depth = 0;
    bool clickable = false;
    bool longClickable = false;
    bool scrollable = false;
    bool checkable = false;
    bool checked = false;
    bool selected = false;
    bool focused = false;
    bool enabled = true;
};

struct UiSelector {                     // empty members are ignored; all others must match
    String text;                        // whole text
    String containedText;               // part of text, description or hint, ignoring ASCII case
    String identifier;
    String type;                        // ignoring ASCII case
};

struct WindowEntry {
    String name;                        // the system cuts names after 20 characters
    String bundleName;
    int64_t windowId = 0;
    int64_t processId = 0;
    int64_t displayId = 0;
    int64_t layer = -1;                 // a higher layer covers a lower one; -1: not shown
    UiArea area;
    bool focused = false;
};

struct CaptureChoice {                  // at most one of the three; none: the whole screen
    String bundleName;                  // topmost window of this app
    int64_t windowId = 0;
    UiArea area;                        // used when right > left
    ImageRequest image;                 // image.area is ignored
};

bool HasSize(const UiArea& area) noexcept;                                     // right > left and bottom > top
// Only passive compositor layers can be ignored when checking for overlapping windows.
bool IsSceneBoardSurface(const WindowEntry& entry);
// Nodes in document order, every parent before its children. The nameless node around all windows is left out.
bool ParseUiTree(const String& jsonText, Array<UiNode>& nodes, String& problem);
class JsonValue;
bool HasEmptyUiArgument(const JsonValue& arguments);
bool HasCondition(const UiSelector& selector) noexcept;                        // at least one member is not empty
Array<size_t> FindNodes(const Array<UiNode>& nodes, const UiSelector& selector);   // indexes of matching nodes that have a size
String DescribeEmptyTree(const String& bundleName, int64_t windowId);          // reason for a tree without nodes, a text for the user
String DescribeNode(const UiNode& node);                                       // Button "Add" id=add [1501,1063][1619,1139] clickable
// In strict mode, passing countMatches permits positive evidence from valid rows
// when the total is missing or includes unlisted sessions. Never infer absence then.
Array<WindowEntry> ParseWindowList(const String& windowText, const String& processText, bool requireComplete = false,
                                  bool* countMatches = nullptr);
String UiTreeLockName(const String& deviceSerial);                             // SystemLock that is held while a device exports its control tree

class UiInspector {
public:
    UiInspector(const HdcClient& hdcClient, const String& deviceSerial);       // the client must outlive the inspector
    // bundleName empty and windowId 0: all windows. No matching window gives true and no nodes.
    // Exports of one device take turns, because the device fails when they overlap.
    bool ReadTree(const String& bundleName, int64_t windowId, Array<UiNode>& nodes, String& problem) const;
    // Waits at most turnMilliseconds for its turn. busy: the turn did not come in time, a later call may succeed.
    // deadline is an optional GetTickCount64 deadline for the entire export, separate from lock waiting.
    bool ReadTreeWithin(const String& bundleName, int64_t windowId, uint32_t turnMilliseconds, Array<UiNode>& nodes,
                        String& problem, bool& busy, uint64_t deadline = 0) const;
    bool ReadWindows(Array<WindowEntry>& windows, String& problem) const;
    // An absolute GetTickCount64 deadline. Zero keeps the usual single-query timeout.
    // A hidden-state assertion cannot rely on a partially parsed window list.
    bool ReadWindowsWithin(Array<WindowEntry>& windows, String& problem, uint64_t deadline, bool requireComplete = false,
                           bool* countMatches = nullptr, bool* deadlineReached = nullptr) const;
    // missing is only set for a verified absence, never for an ambiguous or covered window.
    bool ReadCaptureWindow(const CaptureChoice& choice, WindowEntry& selected, String& problem,
                           uint64_t deadline = 0, bool* missing = nullptr) const;
    bool Capture(const CaptureChoice& choice, ImageResult& result, String& problem, uint32_t snapshotTimeoutMs = 30000,
                 bool* captureTimedOut = nullptr) const;
private:
    const HdcClient& client;
    String serial;
};

}  // namespace HarmonyMcp
