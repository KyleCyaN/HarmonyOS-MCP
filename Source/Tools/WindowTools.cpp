#include "Tools/WindowTools.h"

#include "Adapters/AppClient.h"
#include "Adapters/EmulatorCapture.h"
#include "Adapters/UiInspector.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/WideString.h"
#include "Tools/ToolSupport.h"

#include <windows.h>

namespace HarmonyMcp {
namespace {

enum class Kind { Trace, Capture, List, Wait, Drag, Down, Move, Up };

constexpr const char* names[] = {
    "window_trace", "frame_capture", "window_list", "window_wait",
    "mouse_drag", "mouse_down", "mouse_move", "mouse_up"
};

constexpr const char* descriptions[] = {
    "Sample device window bounds, focus and layer with host monotonic timestamps. Optional app/windowId filter. Use waitSeconds=0 then job_status to overlap a drag.",
    "Capture a sequence in a new subdirectory of saveTo. device: guest JPEGs. emulator: only the visible DevEco emulator client including its toolbar, BMPs, no host desktop. Returns manifest and actual sampling times. Use waitSeconds=0 to overlap a drag.",
    "List device windows including IDs, bundle, process, layer and pixel bounds. focused requires visibility, rawFocused reports the OS flag. Optional app or windowId filter.",
    "Wait for an app or windowId to be visible, hidden, focused or at the supplied pixel bounds. timeoutMs defaults to 5000. Zero requests one snapshot.",
    "Perform a continuous left mouse drag, not a touch gesture. Absolute display pixels; durationMs defaults to 800.",
    "Press a mouse button at x,y on the device. Always follow with mouse_up. Use mouse_drag for a continuous gesture.",
    "Move the device mouse to absolute display pixels x,y. Some devices reset button state between uinput commands.",
    "Release the button at the last known position for this device, or supply both x and y."
};

String Schema(Kind kind) {
    String properties("\"device\":{\"type\":\"string\",\"description\":\"HDC serial\"}");
    const char* required = "";
    if (kind == Kind::Trace || kind == Kind::Capture) {
        properties.Append(",\"durationMs\":{\"type\":\"integer\",\"minimum\":50,\"maximum\":30000,\"description\":\"Default 2000\"}"
                          ",\"intervalMs\":{\"type\":\"integer\",\"minimum\":5,\"maximum\":5000,\"description\":\"Requested minimum period, default 16 ms; actual speed varies\"}"
                          ",\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 0, returns a jobId\"}");
    }
    if (kind == Kind::Capture) {
        properties.Append(",\"saveTo\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Absolute output parent inside project roots or cache\"}"
                          ",\"source\":{\"type\":\"string\",\"enum\":[\"device\",\"emulator\"],\"description\":\"Default device\"}"
                          ",\"maxFrames\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":600,\"description\":\"Default 180. Also limited to 768 MiB\"}"
                          ",\"longestSide\":{\"type\":\"integer\",\"minimum\":100,\"maximum\":4096,\"description\":\"Device only, default 960\"}");
        required = "\"saveTo\"";
    } else if (kind <= Kind::Wait) {
        properties.Append(",\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128}"
                          ",\"windowId\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":2147483647}");
        if (kind != Kind::Wait) {
            properties.Append(",\"all\":{\"type\":\"boolean\",\"description\":\"Include hidden and system windows\"}");
        }
        if (kind == Kind::Wait) {
            properties.Append(",\"state\":{\"type\":\"string\",\"enum\":[\"visible\",\"hidden\",\"focused\"],\"description\":\"Default visible\"}"
                              ",\"timeoutMs\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":30000}"
                              ",\"stableSamples\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":10}"
                              ",\"tolerance\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":100}"
                              ",\"x\":{\"type\":\"integer\",\"minimum\":-2147483648,\"maximum\":2147483647}"
                              ",\"y\":{\"type\":\"integer\",\"minimum\":-2147483648,\"maximum\":2147483647}"
                              ",\"width\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":2147483647}"
                              ",\"height\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":2147483647}");
        }
    } else {
        {
            properties.Append(",\"x\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000}"
                              ",\"y\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000}");
            if (kind != Kind::Up) {
                required = "\"x\",\"y\"";
            }
        }
        if (kind == Kind::Drag) {
            properties.Append(",\"toX\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000}"
                              ",\"toY\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":20000}"
                              ",\"durationMs\":{\"type\":\"integer\",\"minimum\":100,\"maximum\":10000}");
            required = "\"x\",\"y\",\"toX\",\"toY\"";
        } else if (kind != Kind::Move) {
            properties.Append(",\"button\":{\"type\":\"string\",\"enum\":[\"left\",\"right\",\"middle\"]}");
        }
    }
    return String("{\"type\":\"object\",\"properties\":{") + properties +
        String("},\"required\":[") + String(required) + String("],\"additionalProperties\":false}");
}

int64_t Now() {
    LARGE_INTEGER tick = {}, frequency = {};
    QueryPerformanceCounter(&tick);
    QueryPerformanceFrequency(&frequency);
    return (tick.QuadPart / frequency.QuadPart) * 1000 + (tick.QuadPart % frequency.QuadPart) * 1000 / frequency.QuadPart;
}

bool Matches(const WindowEntry& entry, const JsonValue& args) {
    const String app = args.GetText("app");
    const int64_t id = args.GetInteger("windowId");
    return (app.IsEmpty() || app == entry.bundleName) && (id == 0 || id == entry.windowId);
}

bool Visible(const WindowEntry& entry) {
    return entry.layer >= 0 && HasSize(entry.area);
}

JsonValue DescribeWindow(const WindowEntry& w) {
    JsonValue row = JsonValue::NewObject();
    row.SetInteger("windowId", w.windowId);
    row.SetInteger("processId", w.processId);
    row.SetInteger("displayId", w.displayId);
    row.SetInteger("layer", w.layer);
    row.SetText("name", w.name);
    row.SetText("app", w.bundleName);
    row.SetBoolean("rawFocused", w.focused);
    row.SetBoolean("focused", w.focused && Visible(w));
    row.SetBoolean("visible", Visible(w));
    row.SetInteger("x", w.area.left);
    row.SetInteger("y", w.area.top);
    row.SetInteger("width", w.area.right - w.area.left);
    row.SetInteger("height", w.area.bottom - w.area.top);
    return row;
}

bool AtBounds(const JsonValue& args, const WindowEntry& w) {
    const int64_t tolerance = args.GetInteger("tolerance");
    const char* keys[] = {"x", "y", "width", "height"};
    const int64_t actual[] = {w.area.left, w.area.top, w.area.right - w.area.left, w.area.bottom - w.area.top};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        if (args.Find(keys[i])) {
            const int64_t value = args.GetInteger(keys[i]);
            if (value < actual[i] - tolerance || value > actual[i] + tolerance) {
                return false;
            }
        }
    }
    return true;
}

constexpr int64_t windowResultLimit = 500000;

bool SelectWindows(const Array<WindowEntry>& windows, const JsonValue& args, JsonValue& rows, int64_t budget) {
    rows = JsonValue::NewArray();
    const bool all = args.GetBoolean("all", false);
    const bool targeted = args.Find("app") || args.Find("windowId");
    for (size_t i = 0; i < windows.Count(); ++i) {
        const WindowEntry& w = windows[i];
        // Omit SceneBoard by default, but do not report visible system windows as hidden.
        const bool system = w.name.StartsWith("SCB") && (w.bundleName.IsEmpty() || w.bundleName == "com.ohos.sceneboard");
        if (Matches(w, args) && (all || (Visible(w) && (targeted || !system)))) {
            JsonValue row = DescribeWindow(w);
            budget -= static_cast<int64_t>(row.Serialize().Length()) + 1;
            if (budget < 0) {
                return false;
            }
            rows.Push(Move(row));
        }
    }
    return true;
}

bool Fail(JsonValue& result, const String& problem) {
    result.SetText("problem", problem);
    return false;
}

// Reserve a fresh child directory for one capture and keep it open without delete sharing.
class CaptureFolder {
public:
    explicit CaptureFolder(CaptureWriter output) : writeFile(output) {}
    CaptureFolder(const CaptureFolder&) = delete;
    CaptureFolder& operator=(const CaptureFolder&) = delete;
    ~CaptureFolder() {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }

    bool Create(const Configuration& config, const String& parent, String& problem) {
        String resolved;
        uint32_t error = 0;
        if (!config.CheckWritePath(parent, resolved, problem) || !SamePath(parent, resolved) ||
            !CreateDirectories(parent, error) || !SamePath(ResolveRealPath(parent), parent)) {
            if (problem.IsEmpty()) {
                problem = "The output directory could not be created or has changed.";
            }
            return false;
        }
        path = JoinPath(parent, MakeUniqueName());
        const WideString native(ExtendedPath(path));
        if (!CreateDirectoryW(native.Data(), nullptr)) {
            problem = "Cannot create a new capture directory.";
            return false;
        }
        handle = CreateFileW(native.Data(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION info = {};
        if (handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 || !SamePath(ResolveRealPath(path), path)) {
            problem = "Cannot verify the capture directory.";
            return false;
        }
        return true;
    }

    bool Write(const Configuration& config, const String& name, const String& content, String& problem) const {
        String resolved;
        const String file = JoinPath(path, name);
        uint32_t error = 0;
        if (!config.CheckWritePath(file, resolved, problem) || !SamePath(file, resolved) ||
            !writeFile(file, content, error, false)) {
            if (problem.IsEmpty()) {
                problem = String("Cannot safely create ") + name + ".";
            }
            return false;
        }
        return true;
    }

    String path;

private:
    CaptureWriter writeFile;
    HANDLE handle = INVALID_HANDLE_VALUE;
};

// One in-flight write. Back pressure is bounded to one extra bitmap and
// a frame is published in the manifest only after its atomic write succeeds.
class PendingFrame {
public:
    PendingFrame(const Configuration& config, const CaptureFolder& output)
        : configuration(config), folder(output) {}
    PendingFrame(const PendingFrame&) = delete;
    PendingFrame& operator=(const PendingFrame&) = delete;
    ~PendingFrame() {
        if (work) {
            WaitForThreadpoolWorkCallbacks(work, FALSE);
            CloseThreadpoolWork(work);
        }
    }

    bool Start(String& bytes, JsonValue& sample, String& problem) {
        if (!work) {
            work = CreateThreadpoolWork(Write, this, nullptr);
        }
        if (!work || pending) {
            problem = "Cannot schedule emulator frame write.";
            return false;
        }
        Swap(content, bytes);
        metadata = Move(sample);
        failure.Clear();
        pending = true;
        SubmitThreadpoolWork(work);
        return true;
    }

    bool Drain(JsonValue& samples, int64_t& bytes, int64_t& lastTick, int64_t start, String& problem) {
        if (!pending) {
            return true;
        }
        WaitForThreadpoolWorkCallbacks(work, FALSE);
        pending = false;
        if (!failure.IsEmpty()) {
            problem = failure;
            return false;
        }
        lastTick = start + metadata.GetInteger("tMs");
        bytes += static_cast<int64_t>(content.Length());
        samples.Push(Move(metadata));
        return true;
    }

    bool Active() const { return pending; }
private:
    static void CALLBACK Write(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) {
        auto& self = *static_cast<PendingFrame*>(context);
        self.folder.Write(self.configuration, self.metadata.GetText("file"), self.content, self.failure);
    }

    const Configuration& configuration;
    const CaptureFolder& folder;
    PTP_WORK work = nullptr;
    bool pending = false;
    String content;
    JsonValue metadata;
    String failure;
};

// Keep sub-tick waits local to this job. Never change global timer resolution.
class SampleTimer {
public:
    explicit SampleTimer(bool precise) {
        if (precise) {
            timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                           TIMER_MODIFY_STATE | SYNCHRONIZE);
        }
    }
    SampleTimer(const SampleTimer&) = delete;
    SampleTimer& operator=(const SampleTimer&) = delete;
    ~SampleTimer() {
        if (timer) {
            CloseHandle(timer);
        }
    }
    bool Wait(const Event& stop, uint32_t delay) {
        LARGE_INTEGER due = {};
        due.QuadPart = -10000LL * delay;
        if (!timer || !SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
            return PauseFor(&stop, delay);
        }
        HANDLE events[] = {stop.Handle(), timer};
        return WaitForMultipleObjects(2, events, FALSE, delay + 100) == WAIT_OBJECT_0 + 1;
    }
private:
    HANDLE timer = nullptr;
};

class SampleJob final : public JobTask {
public:
    SampleJob(Kind operation, const Configuration& config, const String& device, const JsonValue& parameters, CaptureWriter output,
              const LocalDeviceIdentity& owner)
        : kind(operation), configuration(config), serial(device), args(parameters), writer(output), identity(owner) {}

    bool Run(const Event& stop, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText("device", serial);
        const HdcClient client(configuration, &stop, &identity);
        UiInspector inspector(client, serial);
        EmulatorCapture emulator;
        CaptureFolder folder(writer);
        String problem;
        const bool frames = kind == Kind::Capture;
        const bool local = frames && args.GetText("source") == String("emulator");
        const int64_t duration = args.GetInteger("durationMs", 2000);
        const int64_t period = args.GetInteger("intervalMs", 16);
        const int64_t limit = frames ? args.GetInteger("maxFrames", 180) : 500;
        if (frames) {
            const bool accelerate = duration >= 1000 && period <= 33 && limit >= 8;
            if (local && !emulator.Open(configuration.EmulatorPath(), serial, problem, accelerate)) {
                return Fail(result, problem);
            }
            if (!folder.Create(configuration, args.GetText("saveTo"), problem)) {
                return Fail(result, problem);
            }
            result.SetText("folder", folder.path);
            result.SetText("source", local ? String("emulator") : String("device"));
        }
        const int64_t start = Now();
        const uint64_t queryDeadline = GetTickCount64() + static_cast<uint64_t>(duration);
        result.SetInteger("startTickMs", start);
        JsonValue samples = JsonValue::NewArray();
        int64_t count = 0;
        int64_t bytes = 0;
        int64_t deadline = start;
        int64_t lastTick = start;
        String reason("duration");
        bool budgetUsed = false;
        ImageResult image;
        PendingFrame pending(configuration, folder);
        SampleTimer timer(local);
        progress.Report(String("sampling"));
        while (!stop.IsSignaled() && Now() < start + duration) {
            if (count + (pending.Active() ? 1 : 0) == limit) {
                reason = String("sampleLimit");
                break;
            }
            if (deadline > Now()) {
                const int64_t delay = deadline - Now();
                if (delay > 0 && !timer.Wait(stop, static_cast<uint32_t>(delay))) {
                    if (!stop.IsSignaled()) {
                        problem = "Failed to wait for the next sample.";
                    }
                    break;
                }
            }
            const int64_t tick = Now();
            if (tick >= start + duration) {
                break;
            }
            // Do not start another worker request that cannot reasonably
            // finish in the remaining sliver of the window. A forced child
            // teardown at every normal deadline costs more than a full frame.
            if (local && pending.Active() && start + duration - tick < 12) {
                break;
            }
            if (local && !identity.Verify(problem)) {
                break;
            }
            JsonValue sample = JsonValue::NewObject();
            sample.SetInteger("tMs", tick - start);
            if (frames) {
                if (local) {
                    const bool captured = emulator.Grab(image.bytes, problem, stop, queryDeadline, budgetUsed);
                    if ((captured || budgetUsed) && !identity.Verify(problem)) {
                        budgetUsed = false;
                        break;
                    }
                    if (!captured) {
                        break;
                    }
                    sample.SetText("backend", emulator.UsedGraphics() ? "graphics" : "printWindow");
                    image.width = static_cast<uint32_t>(emulator.Width());
                    image.height = static_cast<uint32_t>(emulator.Height());
                } else {
                    image = ImageResult();
                    CaptureChoice choice;
                    choice.image.longestSide = static_cast<uint32_t>(args.GetInteger("longestSide", 960));
                    if (!inspector.Capture(choice, image, problem, static_cast<uint32_t>(start + duration - tick), &budgetUsed)) {
                        break;
                    }
                }
                sample.SetInteger("captureMs", Now() - tick);
                if (pending.Active()) {
                    if (!pending.Drain(samples, bytes, lastTick, start, problem)) {
                        break;
                    }
                    ++count;
                }
                if (bytes + static_cast<int64_t>(image.bytes.Length()) > 768LL * 1024 * 1024) {
                    reason = String("byteLimit");
                    break;
                }
                const String name = String::Format("frame-%04lld.%s", static_cast<long long>(count), local ? "bmp" : "jpg");
                sample.SetText("file", name);
                sample.SetInteger("width", image.width);
                sample.SetInteger("height", image.height);
                if (stop.IsSignaled()) {
                    break;
                }
                if (local) {
                    if (!pending.Start(image.bytes, sample, problem)) {
                        break;
                    }
                    deadline = tick + period;
                    if (deadline >= start + duration) {
                        break;
                    }
                    continue;
                }
                if (!folder.Write(configuration, name, image.bytes, problem)) {
                    break;
                }
                bytes += static_cast<int64_t>(image.bytes.Length());
            } else {
                Array<WindowEntry> windows;
                bool countMatches = false;
                if (!inspector.ReadWindowsWithin(windows, problem, queryDeadline, true, &countMatches, &budgetUsed)) {
                    break;
                }
                sample.SetBoolean("windowCountMatches", countMatches);
                sample.SetInteger("queryMs", Now() - tick);
                JsonValue rows;
                if (!SelectWindows(windows, args, rows, windowResultLimit - bytes)) {
                    reason = "resultLimit";
                    break;
                }
                sample.Set("windows", Move(rows));
                const int64_t sampleSize = static_cast<int64_t>(sample.Serialize().Length());
                if (bytes + sampleSize > windowResultLimit) {
                    reason = String("resultLimit");
                    break;
                }
                bytes += sampleSize;
            }
            samples.Push(Move(sample));
            ++count;
            lastTick = tick;
            deadline = tick + period;
            if (deadline >= start + duration) {
                break;
            }
        }
        if (pending.Active()) {
            if (pending.Drain(samples, bytes, lastTick, start, problem)) {
                ++count;
            } else {
                budgetUsed = false;
            }
        }
        // A relative wait can expire a tick before the wall-clock deadline.
        // Only the timeout of the entire remaining budget may end a valid trace.
        if (count > 0 && budgetUsed) {
            problem.Clear();
        }
        // Commit the terminal state once. A cancellation during manifest I/O
        // must not turn a successfully published result into a cancelled job.
        if (stop.IsSignaled()) {
            reason = "cancelled";
            problem = "The sampling job was cancelled.";
        } else if (!problem.IsEmpty()) {
            reason = "failed";
        } else if (count == 0) {
            problem = reason == "resultLimit" ? "The first sample is too large. Filter by app or windowId." :
                "No sample was collected. Increase durationMs.";
        } else if (count == limit) {
            reason = "sampleLimit";
        }
        if (!problem.IsEmpty()) {
            result.SetText("problem", problem);
        }
        result.SetInteger("count", count);
        result.SetInteger("elapsedMs", Now() - start);
        result.SetInteger("sampleSpanMs", lastTick - start);
        result.SetInteger("intervalMs", period);
        // Scheduled slots form [0, duration). Early stops count only through
        // the last successful sample, excluding intentionally skipped slots.
        const int64_t scheduled = reason == "duration" ? (duration + period - 1) / period :
            (count > 0 ? (lastTick - start) / period + 1 : 0);
        result.SetInteger("missedIntervals", scheduled > count ? scheduled - count : 0);
        result.SetText("reason", reason);
        if (frames) {
            result.SetInteger("bytes", bytes);
            JsonValue index = result;
            index.Set("frames", Move(samples));
            String manifestError;
            if (!folder.Write(configuration, "manifest.json", index.SerializePretty(), manifestError)) {
                return Fail(result, problem.IsEmpty() ? manifestError : problem + " " + manifestError);
            }
            result.SetText("manifest", JoinPath(folder.path, "manifest.json"));
        } else {
            result.Set("samples", Move(samples));
        }
        return problem.IsEmpty();
    }

private:
    Kind kind;
    Configuration configuration;
    String serial;
    JsonValue args;
    CaptureWriter writer;
    LocalDeviceIdentity identity;
};

ToolResult ReadOrWait(Kind kind, const JsonValue& args, const ToolContext& context, const String& serial, uint64_t started,
                      const LocalDeviceIdentity& identity) {
    const HdcClient client(*context.configuration, context.cancellation, &identity);
    const UiInspector inspector(client, serial);
    const String state = args.GetText("state", "visible");
    const bool hidden = state == "hidden";
    const int64_t timeout = kind == Kind::Wait ? args.GetInteger("timeoutMs", 5000) : 0;
    // A zero timeout requests a single snapshot; positive timeouts include device selection.
    const uint64_t deadline = timeout > 0 ? started + static_cast<uint64_t>(timeout) : 0;
    int64_t streak = 0;
    WindowEntry previous;
    JsonValue data = JsonValue::NewObject();
    data.SetText("device", serial);
    for (;;) {
        if (context.cancellation && context.cancellation->IsSignaled()) {
            return ToolResult::Failure("The window query was cancelled.");
        }
        String problem;
        Array<WindowEntry> windows;
        bool countMatches = false;
        bool budgetUsed = false;
        const bool read = inspector.ReadWindowsWithin(windows, problem, deadline, true, hidden ? nullptr : &countMatches, &budgetUsed);
        if (context.cancellation && context.cancellation->IsSignaled()) {
            return ToolResult::Failure("The window query was cancelled.");
        }
        const uint64_t now = GetTickCount64();
        data.SetInteger("elapsedMs", static_cast<int64_t>(now - started));
        if (budgetUsed || (deadline != 0 && now >= deadline)) {
            break;
        }
        if (!read) {
            return ToolResult::Failure(problem);
        }
        data.SetBoolean("windowCountMatches", hidden || countMatches);
        if (kind == Kind::List) {
            JsonValue rows;
            if (!SelectWindows(windows, args, rows, windowResultLimit)) {
                return ToolResult::Failure("Too many windows. Filter by app or windowId.");
            }
            data.Set("windows", Move(rows));
            return ToolResult::SuccessWithData(data);
        }
        const WindowEntry* found = nullptr;
        bool unknownOwner = false;
        for (size_t i = 0; i < windows.Count(); ++i) {
            const WindowEntry& w = windows[i];
            if (!Visible(w)) {
                continue;
            }
            if (hidden && args.Find("app") && w.bundleName.IsEmpty() &&
                (!args.Find("windowId") || w.windowId == args.GetInteger("windowId"))) {
                unknownOwner = true;
            }
            if (Matches(w, args) && (state != "focused" || w.focused) &&
                AtBounds(args, w) && (!found || w.layer > found->layer)) {
                found = &w;
            }
        }
        if (!found && unknownOwner) {
            return ToolResult::Failure("Cannot confirm that the app is hidden. A visible window has no process name.");
        }
        if ((found == nullptr) != hidden) {
            streak = 0;
        } else {
            if (found) {
                if (found->windowId != previous.windowId || found->processId != previous.processId ||
                    found->displayId != previous.displayId) {
                    streak = 0;
                }
                previous = *found;
            }
            ++streak;
        }
        if (streak >= args.GetInteger("stableSamples", 1)) {
            data.SetBoolean("matched", true);
            data.SetBoolean("timedOut", false);
            if (found) {
                data.Set("window", DescribeWindow(*found));
            }
            return ToolResult::SuccessWithData(data);
        }
        if (deadline == 0) {
            break;
        }
        const uint64_t remaining = deadline - now;
        if (!PauseFor(context.cancellation, static_cast<uint32_t>(remaining < 50 ? remaining : 50))) {
            return ToolResult::Failure("The wait was cancelled.");
        }
    }
    data.SetBoolean("matched", false);
    data.SetBoolean("timedOut", true);
    return ToolResult::SuccessWithData(data);
}

// State belongs to one tool registry. Never infer a guest coordinate
// from the Windows desktop. A bare uinput -u can release at (0,0).
struct PointerState {
    String serial;
    LocalDeviceIdentity identity;
    int buttons = 0;
    bool positioned = false;
    long long x = 0;
    long long y = 0;
};

class PointerBook {
public:
    PointerState Read(const String& serial) {
        MutexLock lock(mutex);
        for (const auto& point : points) {
            if (point.serial == serial) {
                return point;
            }
        }
        return {};
    }

    void Finish(const Configuration& configuration, uint64_t deadline);

    void Store(const PointerState& point) {
        MutexLock lock(mutex);
        for (size_t i = 0; i < points.Count(); ++i) {
            if (points[i].serial == point.serial) {
                if (!point.positioned && point.buttons == 0) {
                    points.RemoveAt(i);
                } else {
                    points[i] = point;
                }
                return;
            }
        }
        if (point.positioned || point.buttons != 0) {
            points.Push(point);
        }
    }
private:
    Mutex mutex;
    Array<PointerState> points;
};

// hdc may succeed even when the guest command failed. Some uinput versions
// print a diagnostic and still return zero, so check both channels.
bool RunMouseCommand(const HdcClient& client, const String& serial, const String& command,
                     uint32_t timeout, String& problem, bool* started = nullptr) {
    const String fullCommand = command + " 2>&1; status=$?; echo; echo harmonyMcpMouseExit=$status";
    const HdcOutcome outcome = client.Shell(serial, fullCommand, timeout);
    if (started) {
        *started = outcome.started;
    }
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    const String output = outcome.output.Trim();
    const size_t newline = output.LastIndexOf('\n');
    const String marker = newline == String::notFound ? output : output.Substring(newline + 1);
    const String lower = output.ToLower();
    if (marker != "harmonyMcpMouseExit=0" || lower.Contains("error") || lower.Contains("wrong number") ||
        lower.Contains("invalid") || lower.Contains("usage:") || lower.Contains("fail") || lower.Contains("unknown") ||
        lower.Contains("not found") || lower.Contains("not support") || lower.Contains("unsupported") ||
        lower.Contains("denied") || lower.Contains("out of range")) {
        problem = String("The device did not confirm the mouse command: ") + LimitText(output, 512);
        return false;
    }
    return true;
}

// Called after all workers have joined. Never release a button on a
// replacement device or reposition the cursor to an unconfirmed location.
void PointerBook::Finish(const Configuration& configuration, uint64_t deadline) {
    for (const auto& point : points) {
        if (!point.buttons || GetTickCount64() >= deadline) {
            continue;
        }
        SystemLock reservation(DeviceLockName(point.serial));
        if (reservation.Lock(0, nullptr) != LockOutcome::Locked) {
            continue;
        }
        const HdcClient client(configuration, nullptr, &point.identity);
        for (int button = 0; button < 3; ++button) {
            const uint64_t now = GetTickCount64();
            if ((point.buttons & (1 << button)) && now < deadline) {
                String ignored;
                const String release = point.positioned ?
                    String::Format("uinput -M -m %lld %lld -u %d", point.x, point.y, button) :
                    String::Format("uinput -M -u %d", button);
                RunMouseCommand(client, point.serial, release, static_cast<uint32_t>(deadline - now), ignored);
            }
        }
    }
    points.Clear();
}

// Keep the device reservation on the original worker through delivery. This
// prevents an old rollback from releasing a newer press on the same device.
class PendingPress final : public UndeliveredAction {
public:
    PendingPress(PointerBook& pointers, const Configuration& config, const PointerState& state, int button,
                 OwnedPointer<SystemLock> lock)
        : book(pointers), configuration(config), point(state), code(button), reservation(Move(lock)) {}

    void Run() override {
        const String release = String::Format("uinput -M -m %lld %lld -u %d", point.x, point.y, code);
        String problem;
        if (point.identity.Verify(problem) &&
            RunMouseCommand(HdcClient(configuration, nullptr, &point.identity), point.serial, release, 2000, problem)) {
            point.buttons &= ~(1 << code);
        }
        point.positioned = false;
        point.x = point.y = 0;
        book.Store(point);
    }
private:
    PointerBook& book;
    const Configuration& configuration;
    PointerState point;
    int code;
    OwnedPointer<SystemLock> reservation;
};

ToolResult Mouse(PointerBook& book, Kind kind, const JsonValue& args, const ToolContext& context, const String& serial,
                 PortOwnerFunction lookup) {
    OwnedPointer<SystemLock> reservation(new SystemLock(DeviceLockName(serial)));
    const LockOutcome locked = reservation->Lock(0, context.cancellation);
    if (locked != LockOutcome::Locked) {
        return ToolResult::Failure(locked == LockOutcome::Cancelled ? "The operation was cancelled." :
            "Cannot reserve the device for mouse input. Check running jobs.");
    }
    String problem;
    PointerState point;
    point.serial = serial;
    PointerState previous = book.Read(serial);
    if (!point.identity.Capture(serial, problem, lookup)) {
        previous.positioned = false;
        book.Store(previous);
        return ToolResult::Failure(problem);
    }
    if (!previous.serial.IsEmpty() && !previous.identity.SameOwner(point.identity)) {
        // Reusing an HDC port does not transfer button state to its new owner.
        book.Store(point);
        previous = PointerState();
        problem.Clear();
    }
    const HdcClient client(*context.configuration, context.cancellation);
    const String button = args.GetText("button", "left");
    int code = button == "middle" ? 2 : button == "right" ? 1 : 0;
    int buttons = previous.buttons;
    long long x = args.GetInteger("x");
    long long y = args.GetInteger("y");
    const long long duration = args.GetInteger("durationMs", 800);
    String command;
    if (kind == Kind::Drag) {
        if (buttons != 0) {
            return ToolResult::Failure("Release the held mouse buttons with mouse_up before starting a drag.");
        }
        command = String::Format("uinput -M -g %lld %lld %lld %lld %lld", x, y,
            static_cast<long long>(args.GetInteger("toX")), static_cast<long long>(args.GetInteger("toY")), duration);
    } else if (kind == Kind::Up) {
        if ((args.Find("x") != nullptr) != (args.Find("y") != nullptr)) {
            return ToolResult::Failure("Supply both x and y or neither.");
        }
        if (!args.Find("button") && buttons != 0) {
            if ((buttons & (buttons - 1)) != 0) {
                return ToolResult::Failure("More than one button was pressed. Specify which button to release.");
            }
            code = buttons == 4 ? 2 : buttons == 2 ? 1 : 0;
        }
        if (!args.Find("x")) {
            if (!previous.positioned) {
                return ToolResult::Failure("No mouse position in this session. Supply x and y.");
            }
            x = previous.x;
            y = previous.y;
        }
        command = String::Format("uinput -M -m %lld %lld -u %d", x, y, code);
    } else {
        command = String::Format("uinput -M -m %lld %lld", x, y);
        if (kind == Kind::Down) {
            command.Append(String::Format(" -i 30 -d %d", code));
        }
    }
    if (!point.identity.Verify(problem)) {
        previous.positioned = false;
        book.Store(previous);
        return ToolResult::Failure(problem);
    }
    const int64_t tick = Now();
    bool started = false;
    if (!RunMouseCommand(client, serial, command, static_cast<uint32_t>(duration + 5000), problem, &started) ||
        (context.cancellation && context.cancellation->IsSignaled())) {
        if (problem.IsEmpty()) {
            problem = "The operation was cancelled.";
        }
        if (!started) {
            return ToolResult::Failure(problem);
        }
        // Forget the position, but preserve every button not confirmed up.
        if (kind == Kind::Move && buttons != 0 && previous.positioned) {
            x = previous.x;
            y = previous.y;
        }
        if (kind == Kind::Drag || kind == Kind::Down || kind == Kind::Up) {
            buttons |= 1 << code;
        }
        const HdcClient cleanup(*context.configuration, nullptr, &point.identity);
        for (int i = 0; i < 3; ++i) {
            if ((buttons & (1 << i)) != 0) {
                String detail;
                const String release = String::Format("uinput -M -m %lld %lld -u %d", x, y, i);
                if (point.identity.Verify(detail) && RunMouseCommand(cleanup, serial, release, 2000, detail)) {
                    buttons &= ~(1 << i);
                } else {
                    problem.Append(String::Format(" Could not confirm release of mouse button %d. Retry mouse_up with coordinates.", i));
                }
            }
        }
        point.buttons = buttons;
        book.Store(point);
        return ToolResult::Failure(problem);
    }
    if (!point.identity.Verify(problem)) {
        point.buttons = buttons;
        if (kind == Kind::Down || kind == Kind::Up || kind == Kind::Drag) {
            point.buttons |= 1 << code;
        }
        book.Store(point);
        return ToolResult::Failure(problem);
    }
    JsonValue data = JsonValue::NewObject();
    data.SetText("device", serial);
    data.SetText("action", names[static_cast<unsigned>(kind)]);
    data.SetInteger("startTickMs", tick);
    data.SetInteger("elapsedMs", Now() - tick);
    data.SetBoolean("issued", true);
    JsonValue position = JsonValue::NewObject();
    point.x = kind == Kind::Drag ? args.GetInteger("toX") : x;
    point.y = kind == Kind::Drag ? args.GetInteger("toY") : y;
    point.positioned = true;
    point.buttons = buttons;
    position.SetInteger("x", point.x);
    position.SetInteger("y", point.y);
    if (kind == Kind::Down) {
        point.buttons |= 1 << code;
        if (context.onUndelivered && !(buttons & (1 << code))) {
            context.onUndelivered->Reset(new PendingPress(book, *context.configuration, point, code, Move(reservation)));
        }
    } else if (kind == Kind::Up) {
        point.buttons &= ~(1 << code);
    }
    book.Store(point);
    data.Set("position", Move(position));
    if (kind == Kind::Down || kind == Kind::Move) {
        data.SetText("hint", "Use mouse_drag if the system drops the held button between calls.");
    }
    return ToolResult::SuccessWithData(data);
}

class WindowTool final : public Tool {
public:
    WindowTool(Kind operation, PointerBook* shared, PortOwnerFunction lookup, CaptureWriter output)
        : kind(operation), pointers(shared ? shared : &storage), findOwner(lookup), writer(output) {}
    PointerBook* Pointers() { return pointers; }
    void EndSession(const Configuration& config, uint64_t deadline) override {
        if (kind == Kind::Drag) {
            pointers->Finish(config, deadline);
        }
    }

    ToolDescription Describe() const override {
        const unsigned index = static_cast<unsigned>(kind);
        const String schema = Schema(kind);
        ToolDescription result = MakeToolDescription(names[index], names[index], descriptions[index], schema.Data());
        result.readOnly = kind == Kind::List || kind == Kind::Wait || kind == Kind::Trace;
        result.destructive = kind >= Kind::Drag;
        return result;
    }

    ToolResult Execute(const JsonValue& args, const ToolContext& context) override {
        if (!context.configuration) {
            return ToolResult::Failure("The configuration is not available.");
        }
        if (args.Find("app") && !IsValidBundleName(args.GetText("app"))) {
            return ToolResult::Failure("Invalid app name.");
        }
        if (kind == Kind::Wait) {
            if (!args.Find("app") && !args.Find("windowId")) {
                return ToolResult::Failure("window_wait needs app or windowId.");
            }
            if (args.GetText("state") == "hidden" &&
                (args.Find("x") || args.Find("y") || args.Find("width") || args.Find("height"))) {
                return ToolResult::Failure("Hidden windows cannot be matched by bounds.");
            }
        }
        String serial;
        String problem;
        const HdcClient client(*context.configuration, context.cancellation);
        const uint64_t started = GetTickCount64();
        const int64_t timeout = kind == Kind::Wait ? args.GetInteger("timeoutMs", 5000) : 0;
        const uint32_t budget = timeout > 0 && timeout < 15000 ? static_cast<uint32_t>(timeout) : 15000;
        String path;
        if (kind == Kind::Capture) {
            if (!context.configuration->CheckWritePath(args.GetText("saveTo"), path, problem)) {
                return ToolResult::Failure(problem);
            }
            if (FileExists(path)) {
                return ToolResult::Failure("saveTo must be a directory.");
            }
        }
        if (!client.SelectDevice(args.GetText("device"), serial, problem, budget)) {
            const uint64_t elapsed = GetTickCount64() - started;
            if (timeout > 0 && elapsed >= static_cast<uint64_t>(timeout) &&
                !(context.cancellation && context.cancellation->IsSignaled())) {
                JsonValue data = JsonValue::NewObject();
                data.SetText("device", args.GetText("device"));
                data.SetInteger("elapsedMs", static_cast<int64_t>(elapsed));
                data.SetBoolean("matched", false);
                data.SetBoolean("timedOut", true);
                return ToolResult::SuccessWithData(data);
            }
            return ToolResult::Failure(problem);
        }
        LocalDeviceIdentity identity;
        if ((kind == Kind::Capture || kind == Kind::Trace || kind == Kind::Wait || kind == Kind::List) &&
            !identity.Capture(serial, problem, findOwner)) {
            return ToolResult::Failure(problem);
        }
        if (kind == Kind::Capture || kind == Kind::Trace) {
            JsonValue parameters = args;
            if (kind == Kind::Capture) {
                parameters.SetText("saveTo", path);
            }
            return StartJob(context, names[static_cast<unsigned>(kind)],
                OwnedPointer<JobTask>(new SampleJob(kind, *context.configuration, serial, parameters, writer, identity)),
                args.GetInteger("waitSeconds"));
        }
        if (kind == Kind::List || kind == Kind::Wait) {
            return ReadOrWait(kind, args, context, serial, started, identity);
        }
        return Mouse(*pointers, kind, args, context, serial, findOwner);
    }

private:
    Kind kind;
    PointerBook storage;
    PointerBook* pointers;
    PortOwnerFunction findOwner;
    CaptureWriter writer;
};

}  // namespace

bool RegisterWindowTools(ToolRegistry& registry, PortOwnerFunction lookup, CaptureWriter writer) {
    // The registry owns all tool objects until its execution threads finish.
    PointerBook* book = nullptr;
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        auto* tool = new WindowTool(static_cast<Kind>(i), book, lookup, writer ? writer : WriteWholeFile);
        if (static_cast<Kind>(i) == Kind::Drag) {
            book = tool->Pointers();
        }
        if (!registry.Add(OwnedPointer<Tool>(tool))) {
            return false;
        }
    }
    return true;
}

}  // namespace HarmonyMcp
