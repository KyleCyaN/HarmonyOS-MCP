#include "TestFramework.h"

#include "Adapters/EmulatorCapture.h"
#include "App/Application.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "FakeDeveco.h"
#include "Mcp/Server.h"
#include "Mcp/SchemaValidator.h"
#include "ToolTestSupport.h"
#include "Tools/WindowTools.h"

#include <windows.h>

namespace HarmonyMcp {
namespace {

void Rules(FakeDeveco& fake) {
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerDevice\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"hidumper","output":"demo0 0 77 62 1 102 0 110 0 [ 10 5 20 10 ] [ 0 0 ]\nSCBDesktop4 0 78 7 2001 1 0 2 0 [ 0 0 40 20 ]\nFocus window: 62\nTotal window num: 2\nharmonyMcpProcesses\n77 com.example.demo\n78 com.ohos.sceneboard\n"},
        {"match":"snapshot_display","uses":1,"output":"success: snapshot display 0\nharmonyMcpFile\niVBORw0KGgoAAAANSUhEUgAAACgAAAAUCAIAAABwJOjsAAAAJ0lEQVR42mP4z8BANqJA63+GUYtHLR61eNTiUYtHLR61eNTikWMxAGDtHQ7V1k7XAAAAAElFTkSuQmCC"},
        {"match":"snapshot_display","output":"capture failed\n"},
        {"match":"uinput","output":"OK\nharmonyMcpMouseExit=0\n"}
    ])json");
}

ToolResult RunInSession(ToolRegistry& registry, const char* name, const String& input, FakeDeveco& fake,
                        JobManager* jobs = nullptr, const Event* cancellation = nullptr,
                        OwnedPointer<UndeliveredAction>* rollback = nullptr) {
    JsonValue args;
    JsonParseError error;
    String problem;
    if (!registry.Find(name) || !ParseJson(input, args, error) ||
        !ValidateJson(*registry.FindInputSchema(name), args, problem)) {
        return ToolResult::Failure(String("schema: ") + problem);
    }
    ToolContext context;
    context.configuration = &fake.Settings();
    context.jobs = jobs;
    context.cancellation = cancellation;
    context.onUndelivered = rollback;
    return registry.Find(name)->Execute(args, context);
}

ToolResult RunWindowTool(const char* name, const String& input, FakeDeveco& fake, JobManager* jobs = nullptr) {
    ToolRegistry registry;
    if (!RegisterTools(registry)) {
        return ToolResult::Failure("The tools could not be registered.");
    }
    return RunInSession(registry, name, input, fake, jobs);
}

size_t MatchingCalls(const FakeDeveco& fake, const char* part) {
    const JsonValue calls = fake.HdcCalls();
    size_t found = 0;
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).Contains(part)) {
            ++found;
        }
    }
    return found;
}

struct DragCall {
    FakeDeveco* fake = nullptr;
    Event stop;
    ToolResult result;
};

int64_t pointerPid = 0;
uint64_t pointerCreated = 0;

PortOwner PointerOwner(uint16_t port) {
    PortOwner owner;
    owner.found = port == 5555 && pointerPid > 0;
    owner.processId = pointerPid;
    owner.created = pointerCreated;
    return owner;
}

void RunDelayedDrag(void* data) {
    auto& call = *static_cast<DragCall*>(data);
    ToolRegistry registry;
    if (!RegisterTools(registry)) {
        return;
    }
    call.result = RunInSession(registry, "mouse_drag", R"({"x":12,"y":13,"toX":40,"toY":20})",
                               *call.fake, nullptr, &call.stop);
}

}  // namespace

TEST_CASE(WindowFilterAndWait) {
    FakeDeveco fake("WindowFilterAndWait");
    REQUIRE(fake.IsReady());
    Rules(fake);
    const JsonValue data = DataOf(RunWindowTool("window_list", R"({"app":"com.example.demo"})", fake));
    const JsonValue* windows = data.Find("windows");
    REQUIRE(windows && windows->Count() == 1);
    CHECK_INTEGER(windows->ItemAt(0).GetInteger("windowId"), 62);
    CHECK_INTEGER(windows->ItemAt(0).GetInteger("width"), 20);
    CHECK_INTEGER(windows->ItemAt(0).GetInteger("processId"), 77);
    CHECK_INTEGER(windows->ItemAt(0).GetInteger("layer"), 110);
    CHECK(windows->ItemAt(0).GetBoolean("focused"));
    const JsonValue wait = DataOf(RunWindowTool("window_wait",
        R"({"windowId":62,"state":"focused","width":21,"tolerance":1,"stableSamples":2})", fake));
    CHECK(wait.GetBoolean("matched", false));
    CHECK(DataOf(RunWindowTool("window_wait", R"({"windowId":63,"timeoutMs":0})", fake)).GetBoolean("timedOut", false));
    CHECK(DataOf(RunWindowTool("window_wait", R"({"windowId":63,"state":"hidden"})", fake)).GetBoolean("matched", false));
    CHECK(RunWindowTool("window_wait", "{}", fake).IsError());
    CHECK(RunWindowTool("window_wait", R"({"windowId":62,"state":"hidden","x":10})", fake).IsError());
    CHECK(RunWindowTool("window_wait", R"({"windowId":62,"all":true})", fake).IsError());
}

TEST_CASE(WindowListFiltersAndHiddenState) {
    FakeDeveco fake("WindowListFiltersAndHiddenState");
    REQUIRE(fake.IsReady());
    Rules(fake);
    const JsonValue normal = DataOf(RunWindowTool("window_list", "{}", fake));
    REQUIRE(normal.Find("windows") && normal.Find("windows")->Count() == 1);
    CHECK_INTEGER(normal.Find("windows")->ItemAt(0).GetInteger("windowId"), 62);
    const JsonValue all = DataOf(RunWindowTool("window_list", R"({"all":true})", fake));
    REQUIRE(all.Find("windows") && all.Find("windows")->Count() == 2);
    const JsonValue exact = DataOf(RunWindowTool("window_list", R"({"windowId":7})", fake));
    REQUIRE(exact.Find("windows") && exact.Find("windows")->Count() == 1);
    CHECK_TEXT(exact.Find("windows")->ItemAt(0).GetText("app").Data(), "com.ohos.sceneboard");
    const JsonValue conflict = DataOf(RunWindowTool("window_list", R"({"app":"com.example.demo","windowId":7})", fake));
    REQUIRE(conflict.Find("windows") && conflict.Find("windows")->Count() == 0);
    const size_t previous = MatchingCalls(fake, "hidumper");
    const JsonValue hidden = DataOf(RunWindowTool("window_wait", R"({"windowId":7,"state":"hidden","timeoutMs":0})", fake));
    CHECK(hidden.GetBoolean("timedOut"));
    CHECK(!hidden.GetBoolean("matched", true));
    CHECK_INTEGER(MatchingCalls(fake, "hidumper"), previous + 1);
}

TEST_CASE(WindowWaitRejectsUnreliableAbsence) {
    FakeDeveco fake("WindowWaitRejectsUnreliableAbsence");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"deviceOne\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"hidumper","uses":1,"output":"permission denied\nharmonyMcpProcesses\n77 com.example.demo\n"},
        {"match":"hidumper","uses":1,"output":"demo 0 77 62 1 102 0 110 0 [ 9223372036854775807 0 2 4 ]\nother 0 78 64 1 102 0 110 0 [ 1 2 3 4 ]\nharmonyMcpProcesses\n77 com.example.demo\n78 com.example.other\n"},
        {"match":"hidumper","output":"demo 0 77 62 1 102 0 110 0 [ 10 5 20 10 ]\nTotal window num: 1\nharmonyMcpProcesses\n78 com.example.other\n"}
    ])json");
    const String byId = R"({"windowId":62,"state":"hidden","timeoutMs":0})";
    CHECK(RunWindowTool("window_wait", byId, fake).IsError());
    CHECK(RunWindowTool("window_wait", byId, fake).IsError());
    const ToolResult unknown = RunWindowTool("window_wait", R"({"app":"com.example.demo","state":"hidden","timeoutMs":0})", fake);
    CHECK(unknown.IsError());
    CHECK(TextOf(unknown).Contains("visible window has no process name"));
    CHECK_INTEGER(MatchingCalls(fake, "hidumper"), 3);
}

TEST_CASE(WindowWaitValidatesBeforeSelectingAndRequiresTotalForAbsence) {
    FakeDeveco fake("WindowWaitEvidence");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerF\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"hidumper","output":"demo 0 77 62 1 102 0 -1 0 [ 10 5 20 10 ]\nFocus window: 62\nharmonyMcpProcesses\n77 com.example.demo\n"}
    ])json");
    CHECK(RunWindowTool("window_wait", R"({"timeoutMs":1})", fake).IsError());
    CHECK(RunWindowTool("window_wait", R"({"app":"com.example.demo","state":"hidden","width":5,"timeoutMs":1})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "list targets"), 0);
    CHECK(RunWindowTool("window_wait", R"({"windowId":99,"state":"hidden","timeoutMs":0})", fake).IsError());
    const JsonValue list = DataOf(RunWindowTool("window_list", R"({"all":true})", fake));
    CHECK(!list.GetBoolean("windowCountMatches", true));
    REQUIRE(list.Find("windows") && list.Find("windows")->Count() == 1);
    const JsonValue& row = list.Find("windows")->ItemAt(0);
    CHECK(row.GetBoolean("rawFocused"));
    CHECK(!row.GetBoolean("focused", true));
}

TEST_CASE(WindowWaitRejectsMalformedWindowMetadata) {
    FakeDeveco fake("WindowWaitRejectsMalformedWindowMetadata");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"deviceOne\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"hidumper","output":"demo 0 invalid 62 1 102 0 110 0 [ 10 5 20 10 ]\nother 0 78 64 1 102 0 110 0 [ 1 2 3 4 ]\nharmonyMcpProcesses\n77 com.example.demo\n78 com.example.other\n"}
    ])json");
    CHECK(RunWindowTool("window_list", "{}", fake).IsError());
    CHECK(RunWindowTool("window_wait", R"({"windowId":62,"state":"hidden","timeoutMs":0})", fake).IsError());
    CHECK(RunWindowTool("window_wait", R"({"app":"com.example.demo","state":"hidden","timeoutMs":0})", fake).IsError());
}

TEST_CASE(WindowWaitRestartsStreakForReusedWindowId) {
    FakeDeveco fake("WindowWaitRestartsStreakForReusedWindowId");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"deviceOne\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"hidumper","uses":1,"output":"main 0 77 62 1 102 0 110 0 [ 10 5 20 10 ]\nharmonyMcpProcesses\n77 com.example.demo\n"},
        {"match":"hidumper","output":"main 0 80 62 1 102 0 110 0 [ 10 5 20 10 ]\nharmonyMcpProcesses\n80 com.example.demo\n"}
    ])json");
    const JsonValue wait = DataOf(RunWindowTool("window_wait", R"({"windowId":62,"stableSamples":2})", fake));
    REQUIRE(wait.GetBoolean("matched") && wait.Find("window"));
    CHECK_INTEGER(wait.Find("window")->GetInteger("processId"), 80);
    CHECK_INTEGER(MatchingCalls(fake, "hidumper"), 3);
}

// Message-only window on another thread: no emulator, desktop or user input
// required. A same-thread SendMessageTimeout would ignore the timeout.
struct ProbeWindow {
    Event ready;
    Event stop;
    HWND handle = nullptr;
};

LRESULT CALLBACK SlowFrameResponse(HWND window, UINT message, WPARAM word, LPARAM parameter) {
    if (message == WM_NULL) {
        Sleep(400);
        return 0;
    }
    return DefWindowProcW(window, message, word, parameter);
}

void RunProbeWindow(void* context) {
    auto& probe = *static_cast<ProbeWindow*>(context);
    WNDCLASSW type = {};
    type.lpfnWndProc = SlowFrameResponse;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"HarmonyMcpCaptureProbe";
    if (!RegisterClassW(&type)) {
        probe.ready.Signal();
        return;
    }
    probe.handle = CreateWindowExW(0, type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                   nullptr, type.hInstance, nullptr);
    probe.ready.Signal();
    if (probe.handle) {
        HANDLE done = probe.stop.Handle();
        while (MsgWaitForMultipleObjects(1, &done, FALSE, 5000, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) {
            MSG message = {};
            PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        }
        DestroyWindow(probe.handle);
    }
    UnregisterClassW(type.lpszClassName, type.hInstance);
}

TEST_CASE(EmulatorFrameAcceptsDelayedWindowResponse) {
    ProbeWindow probe;
    Thread thread;
    REQUIRE(thread.Start(RunProbeWindow, &probe));
    const bool ready = probe.ready.Wait(5000);
    CHECK(ready && probe.handle && FrameWait::WaitForResponse(probe.handle));
    probe.stop.Signal();
    thread.Join();
}

TEST_CASE(EmulatorFrameTimeoutSeparatesTailFromStall) {
    const FrameWait tail(31);
    CHECK_INTEGER(tail.milliseconds, 31);
    CHECK(tail.usesRemainingBudget);
    const FrameWait stall(2501);
    CHECK_INTEGER(stall.milliseconds, 2500);
    CHECK(!stall.usesRemainingBudget);
    CHECK(FrameWait(2500).usesRemainingBudget);
    CHECK_INTEGER(FrameWait(0).milliseconds, 0);
    CHECK(!FrameWait(UINT64_MAX).usesRemainingBudget);
}

TEST_CASE(WindowTraceRetainsCompletedSamplesAtDeadline) {
    FakeDeveco fake("WindowTraceTail");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerDevice\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"hidumper","uses":1,"output":"demo 0 77 62 1 102 0 110 0 [ 10 5 20 10 ]\nTotal window num: 1\nharmonyMcpProcesses\n77 com.demo\n"},
        {"match":"hidumper","delayMilliseconds":3000,"output":"late"}
    ])json");
    JobManager jobs;
    const JsonValue trace = DataOf(RunWindowTool("window_trace",
        R"({"windowId":62,"durationMs":1100,"intervalMs":300,"waitSeconds":5})", fake, &jobs));
    REQUIRE(trace.Find("result") != nullptr);
    CHECK(trace.GetText("state") == "succeeded");
    CHECK_INTEGER(trace.Find("result")->GetInteger("count"), 1);
    CHECK(trace.Find("result")->GetText("reason") == "duration");
    CHECK_INTEGER(MatchingCalls(fake, "hidumper"), 2);
}

TEST_CASE(WindowSamplingJobs) {
    FakeDeveco fake("WindowSamplingJobs");
    REQUIRE(fake.IsReady());
    Rules(fake);
    JobManager jobs;
    const JsonValue trace = DataOf(RunWindowTool("window_trace",
        R"({"windowId":62,"durationMs":2000,"intervalMs":3000,"waitSeconds":5})", fake, &jobs));
    REQUIRE(trace.Find("result") != nullptr);
    CHECK_INTEGER(trace.Find("result")->GetInteger("count"), 1);
    CHECK_INTEGER(trace.Find("result")->GetInteger("missedIntervals", -1), 0);
    const JsonValue* samples = trace.Find("result")->Find("samples");
    REQUIRE(samples && samples->Count() == 1);
    const JsonValue* windows = samples->ItemAt(0).Find("windows");
    REQUIRE(windows && windows->Count() == 1);
    CHECK_INTEGER(windows->ItemAt(0).GetInteger("windowId"), 62);
    CHECK(samples->ItemAt(0).GetInteger("queryMs", -1) >= 0);
    JsonValue args = JsonValue::NewObject();
    args.SetText("saveTo", fake.Settings().projectRoots[0]);
    args.SetInteger("durationMs", 1000);
    args.SetInteger("maxFrames", 1);
    args.SetInteger("waitSeconds", 5);
    const ToolResult frame = RunWindowTool("frame_capture", args.Serialize(), fake, &jobs);
    REQUIRE(!frame.IsError());
    const JsonValue cap = DataOf(frame);
    REQUIRE(cap.Find("result") != nullptr);
    CHECK_INTEGER(cap.Find("result")->GetInteger("count"), 1);
    const JsonValue& result = *cap.Find("result");
    const String manifest = result.GetText("manifest");
    const String folder = result.GetText("folder");
    CHECK(IsPathInside(folder, fake.Settings().projectRoots[0]));
    CHECK(SamePath(ParentOf(manifest), folder));
    CHECK_TEXT(result.GetText("source").Data(), "device");
    String content;
    uint32_t systemError = 0;
    REQUIRE(ReadWholeFile(manifest, 65536, content, systemError));
    JsonValue parsed;
    JsonParseError error;
    REQUIRE(ParseJson(content, parsed, error));
    CHECK_TEXT(cap.GetText("state").Data(), "succeeded");
    CHECK_TEXT(parsed.GetText("reason").Data(), "sampleLimit");
    CHECK(parsed.GetText("reason") == result.GetText("reason"));
    const JsonValue* frames = parsed.Find("frames");
    REQUIRE(frames && frames->Count() == 1);
    const JsonValue& first = frames->ItemAt(0);
    CHECK_INTEGER(first.GetInteger("width"), 40);
    CHECK_INTEGER(first.GetInteger("height"), 20);
    CHECK(first.GetInteger("captureMs", -1) >= 0);
    CHECK(first.GetInteger("tMs", -1) >= 0);
    REQUIRE(ReadWholeFile(JoinPath(folder, first.GetText("file")), 65536, content, systemError));
    CHECK_INTEGER(content.Length(), result.GetInteger("bytes"));
    CHECK(content.StartsWith(String("\xFF\xD8", 2)));
}

TEST_CASE(WindowCaptureKeepsPartialManifest) {
    FakeDeveco fake("WindowCaptureKeepsPartialManifest");
    REQUIRE(fake.IsReady());
    Rules(fake);
    JobManager jobs;
    JsonValue args = JsonValue::NewObject();
    args.SetText("saveTo", fake.Settings().cacheRoot);
    args.SetInteger("durationMs", 3000);
    args.SetInteger("maxFrames", 2);
    args.SetInteger("waitSeconds", 5);
    const ToolResult failure = RunWindowTool("frame_capture", args.Serialize(), fake, &jobs);
    REQUIRE(failure.IsError());
    const JsonValue job = DataOf(failure);
    REQUIRE(job.Find("result") != nullptr);
    const JsonValue& result = *job.Find("result");
    CHECK_INTEGER(MatchingCalls(fake, "snapshot_display"), 2);
    CHECK_INTEGER(result.GetInteger("count"), 1);
    String content;
    uint32_t systemError = 0;
    REQUIRE(ReadWholeFile(result.GetText("manifest"), 65536, content, systemError));
    JsonValue index;
    JsonParseError error;
    REQUIRE(ParseJson(content, index, error));
    CHECK_TEXT(index.GetText("reason").Data(), "failed");
    const JsonValue* frames = index.Find("frames");
    REQUIRE(frames && frames->Count() == 1);
    CHECK(FileExists(JoinPath(result.GetText("folder"), frames->ItemAt(0).GetText("file"))));
}

TEST_CASE(WindowCancelledCaptureMatchesPublishedManifest) {
    FakeDeveco fake("WindowCancelledCapture");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerDevice\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"snapshot_display","delayMilliseconds":5000}
    ])json");
    JobManager jobs;
    JsonValue args = JsonValue::NewObject();
    args.SetText("saveTo", fake.Settings().cacheRoot);
    args.SetInteger("durationMs", 10000);
    const JsonValue job = DataOf(RunWindowTool("frame_capture", args.Serialize(), fake, &jobs));
    const String id = job.GetText("jobId");
    REQUIRE(!id.IsEmpty());
    Event pause;
    for (int i = 0; i < 100 && MatchingCalls(fake, "snapshot_display") == 0; ++i) {
        pause.Wait(20);
    }
    REQUIRE(MatchingCalls(fake, "snapshot_display") == 1);
    REQUIRE(jobs.Cancel(id));
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(id, snapshot, 4000));
    REQUIRE(snapshot.state == JobState::Cancelled);
    String content;
    uint32_t error = 0;
    REQUIRE(ReadWholeFile(snapshot.result.GetText("manifest"), 65536, content, error));
    JsonValue index;
    JsonParseError parseError;
    REQUIRE(ParseJson(content, index, parseError));
    CHECK_TEXT(index.GetText("reason").Data(), "cancelled");
    CHECK(index.GetText("reason") == snapshot.result.GetText("reason"));
    CHECK(index.GetText("problem") == snapshot.result.GetText("problem"));
    CHECK_INTEGER(index.GetInteger("count", -1), 0);
}

TEST_CASE(WindowCancellationDuringManifestCommitKeepsPublishedState) {
    FakeDeveco fake("WindowCancellationDuringManifestCommit");
    REQUIRE(fake.IsReady());
    Rules(fake);
    static Event entered;
    static Event release;
    const CaptureWriter delayed = [](const String& path, const String& content, uint32_t& error, bool overwrite) {
        if (FileNameOf(path) == "manifest.json") {
            entered.Signal();
            release.Wait(4000);
        }
        return WriteWholeFile(path, content, error, overwrite);
    };
    ToolRegistry registry;
    REQUIRE(RegisterWindowTools(registry, PointerOwner, delayed));
    JobManager jobs;
    JsonValue args = JsonValue::NewObject();
    args.SetText("saveTo", fake.Settings().cacheRoot);
    args.SetInteger("maxFrames", 1);
    const JsonValue job = DataOf(RunInSession(registry, "frame_capture", args.Serialize(), fake, &jobs));
    const String id = job.GetText("jobId");
    REQUIRE(!id.IsEmpty());
    const bool writing = entered.Wait(3000);
    const bool cancelled = jobs.Cancel(id);
    release.Signal();
    REQUIRE(writing && cancelled);
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(id, snapshot, 4000));
    REQUIRE(snapshot.state == JobState::Succeeded);
    String content;
    uint32_t error = 0;
    REQUIRE(ReadWholeFile(snapshot.result.GetText("manifest"), 65536, content, error));
    JsonValue index;
    JsonParseError parseError;
    REQUIRE(ParseJson(content, index, parseError));
    CHECK_TEXT(index.GetText("reason").Data(), "sampleLimit");
    CHECK(index.GetText("reason") == snapshot.result.GetText("reason"));
    CHECK_INTEGER(index.GetInteger("count", -1), 1);
    CHECK(!index.Find("problem"));
}

TEST_CASE(WindowCaptureRejectsUnsafePaths) {
    FakeDeveco fake("WindowCaptureRejectsUnsafePaths");
    REQUIRE(fake.IsReady());
    Rules(fake);
    JobManager jobs;
    CHECK(RunWindowTool("frame_capture", R"({"saveTo":"relative"})", fake, &jobs).IsError());
    JsonValue args = JsonValue::NewObject();
    args.SetText("saveTo", JoinPath(fake.ScratchDirectory(), "Other"));
    CHECK(RunWindowTool("frame_capture", args.Serialize(), fake, &jobs).IsError());
    const String existing = JoinPath(fake.Settings().cacheRoot, "existing.txt");
    uint32_t systemError = 0;
    REQUIRE(WriteWholeFile(existing, "preserve", systemError));
    args.SetText("saveTo", existing);
    CHECK(RunWindowTool("frame_capture", args.Serialize(), fake, &jobs).IsError());
    args.SetText("saveTo", fake.Settings().cacheRoot);
    args.SetInteger("maxFrames", 601);
    CHECK(RunWindowTool("frame_capture", args.Serialize(), fake, &jobs).IsError());
    String preserved;
    REQUIRE(ReadWholeFile(existing, 64, preserved, systemError));
    CHECK_TEXT(preserved.Data(), "preserve");
    CHECK(jobs.List().IsEmpty());
    CHECK_INTEGER(MatchingCalls(fake, "snapshot_display"), 0);
}

TEST_CASE(WindowTraceCancelsInBackground) {
    FakeDeveco fake("WindowTraceCancelsInBackground");
    REQUIRE(fake.IsReady());
    Rules(fake);
    JobManager jobs;
    const JsonValue job = DataOf(RunWindowTool("window_trace",
        R"({"durationMs":30000,"intervalMs":5000,"waitSeconds":0})", fake, &jobs));
    const String id = job.GetText("jobId");
    REQUIRE(!id.IsEmpty());
    REQUIRE(jobs.Cancel(id));
    REQUIRE(jobs.WaitForFinish(id, 3000, nullptr));
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(id, snapshot));
    CHECK(snapshot.state == JobState::Cancelled);
}

TEST_CASE(WindowEmulatorCaptureRequiresLocalTarget) {
    EmulatorCapture capture;
    String problem;
    const char* invalid[] = {"", "usb123", "192.0.2.1:5555", "127.0.0.1:0", "127.0.0.1:65536", "127.0.0.1:05555"};
    for (const char* serial : invalid) {
        CHECK(!capture.Open("Emulator.exe", serial, problem));
        CHECK(!problem.IsEmpty());
    }
    String frame("previous frame");
    Event stop;
    bool budgetUsed = true;
    CHECK(!capture.Grab(frame, problem, stop, UINT64_MAX, budgetUsed));
    CHECK(!budgetUsed);
    CHECK(frame.IsEmpty());
    CHECK(!problem.IsEmpty());
}

TEST_CASE(WindowMouseCommands) {
    FakeDeveco fake("WindowMouseCommands");
    REQUIRE(fake.IsReady());
    Rules(fake);
    REQUIRE(!RunWindowTool("mouse_down", R"({"x":25,"y":35,"button":"right"})", fake).IsError());
    REQUIRE(!RunWindowTool("mouse_move", R"({"x":50,"y":70})", fake).IsError());
    CHECK(RunWindowTool("mouse_up", "{}", fake).IsError());
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    ToolContext context;
    context.configuration = &fake.Settings();
    JsonValue point = JsonValue::NewObject();
    point.SetInteger("x", 50);
    point.SetInteger("y", 70);
    REQUIRE(!registry.Find("mouse_move")->Execute(point, context).IsError());
    JsonValue up = JsonValue::NewObject();
    up.SetText("button", "right");
    REQUIRE(!registry.Find("mouse_up")->Execute(up, context).IsError());
    REQUIRE(!RunWindowTool("mouse_drag", R"({"x":25,"y":35,"toX":50,"toY":70,"durationMs":500})", fake).IsError());
    const String calls = fake.HdcCalls().Serialize();
    CHECK(calls.Contains("uinput -M -m 25 35 -i 30 -d 1"));
    CHECK(calls.Contains("uinput -M -m 50 70"));
    CHECK(calls.Contains("uinput -M -m 50 70 -u 1"));
    CHECK(calls.Contains("uinput -M -g 25 35 50 70 500"));
    CHECK(RunWindowTool("mouse_down", R"({"x":-1,"y":1})", fake).IsError());
    CHECK(RunWindowTool("mouse_move", R"({"x":1})", fake).IsError());
    CHECK(RunWindowTool("mouse_up", R"({"button":"bad"})", fake).IsError());
    CHECK(RunWindowTool("mouse_up", R"({"x":18})", fake).IsError());
    CHECK(!RunWindowTool("mouse_up", R"({"x":18,"y":50})", fake).IsError());
    CHECK(RunWindowTool("mouse_drag", R"({"x":0,"y":0,"toX":2,"toY":2,"durationMs":999999})", fake).IsError());
}

TEST_CASE(WindowMouseSeparatesDevicesAndInfersButton) {
    FakeDeveco fake("WindowMouseSeparatesDevicesAndInfersButton");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerA\t\tUSB\tConnected\tlocalhost\thdc\npointerB\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput","output":"OK\nharmonyMcpMouseExit=0\n"}
    ])json");
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    REQUIRE(!RunInSession(registry, "mouse_down", R"({"device":"pointerA","x":8,"y":9,"button":"middle"})", fake).IsError());
    CHECK(RunInSession(registry, "mouse_up", R"({"device":"pointerB"})", fake).IsError());
    CHECK(RunInSession(registry, "mouse_drag", R"({"device":"pointerA","x":8,"y":9,"toX":14,"toY":15})", fake).IsError());
    REQUIRE(!RunInSession(registry, "mouse_move", R"({"device":"pointerA","x":18,"y":19})", fake).IsError());
    REQUIRE(!RunInSession(registry, "mouse_drag", R"({"device":"pointerB","x":11,"y":12,"toX":24,"toY":25})", fake).IsError());
    REQUIRE(!RunInSession(registry, "mouse_up", R"({"device":"pointerA"})", fake).IsError());
    REQUIRE(!RunInSession(registry, "mouse_up", R"({"device":"pointerB"})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M"), 5);
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 8 9 -i 30 -d 2"), 1);
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 18 19 -u 2"), 1);
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 24 25 -u 0"), 1);
}

TEST_CASE(WindowMouseRequiresConfirmedExecution) {
    FakeDeveco fake("WindowMouseRequiresConfirmedExecution");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerC\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput -M -m 10 20","output":"OK\n"},
        {"match":"uinput -M -m 30 40","output":"harmonyMcpMouseExit=1\n"},
        {"match":"uinput -M -m 50 60","output":"invalid button\nharmonyMcpMouseExit=0\n"},
        {"match":"uinput","output":"OK\nharmonyMcpMouseExit=0\n"}
    ])json");
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    REQUIRE(!RunInSession(registry, "mouse_down", R"({"x":7,"y":8,"button":"right"})", fake).IsError());
    CHECK(RunInSession(registry, "mouse_move", R"({"x":10,"y":20})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 7 8 -u 1"), 1);
    CHECK(RunInSession(registry, "mouse_up", "{}", fake).IsError());
    CHECK(RunInSession(registry, "mouse_move", R"({"x":30,"y":40})", fake).IsError());
    CHECK(RunInSession(registry, "mouse_move", R"({"x":50,"y":60})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M"), 5);
    CHECK_INTEGER(MatchingCalls(fake, "harmonyMcpMouseExit="), 5);
}

TEST_CASE(WindowMouseRetainsUnconfirmedReleaseWithoutStaleCoordinates) {
    FakeDeveco fake("WindowMouseRetainsUnconfirmedReleaseWithoutStaleCoordinates");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerE\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput -M -m 10 20","output":"harmonyMcpMouseExit=1\n"},
        {"match":"uinput -M -m 7 8 -u 1","output":"harmonyMcpMouseExit=1\n"},
        {"match":"uinput","output":"OK\nharmonyMcpMouseExit=0\n"}
    ])json");
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    REQUIRE(!RunInSession(registry, "mouse_down", R"({"x":7,"y":8,"button":"right"})", fake).IsError());
    CHECK(RunInSession(registry, "mouse_move", R"({"x":10,"y":20})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 7 8 -u 1"), 1);
    const String drag = R"({"x":18,"y":28,"toX":35,"toY":42})";
    CHECK(RunInSession(registry, "mouse_drag", drag, fake).IsError());
    CHECK(RunInSession(registry, "mouse_up", "{}", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M"), 3);
    REQUIRE(!RunInSession(registry, "mouse_up", R"({"x":18,"y":28})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 18 28 -u 1"), 1);
    CHECK(!RunInSession(registry, "mouse_drag", drag, fake).IsError());
}

TEST_CASE(WindowEndSessionReleasesOnlyOutstandingButtons) {
    FakeDeveco fake("WindowEndSession");
    REQUIRE(fake.IsReady());
    Rules(fake);
    ToolRegistry registry;
    REQUIRE(RegisterWindowTools(registry));
    REQUIRE(!RunInSession(registry, "mouse_down", R"({"x":10,"y":5,"button":"right"})", fake).IsError());
    registry.EndSession(fake.Settings(), GetTickCount64() + 2000);
    CHECK_INTEGER(MatchingCalls(fake, "-u 1"), 1);
    REQUIRE(!RunInSession(registry, "mouse_down", R"({"x":14,"y":8})", fake).IsError());
    REQUIRE(!RunInSession(registry, "mouse_up", "{}", fake).IsError());
    registry.EndSession(fake.Settings(), GetTickCount64() + 2000);
    CHECK_INTEGER(MatchingCalls(fake, "-u 1"), 1);
    CHECK_INTEGER(MatchingCalls(fake, "-u 0"), 1);
}

TEST_CASE(WindowWaitRejectsListenerChangedDuringQuery) {
    FakeDeveco fake("WindowWaitChangedListener");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},
        {"match":"hidumper","output":"demo 0 77 62 1 102 0 110 0 [ 10 5 20 10 ]\nFocus window: 62\nTotal window num: 1\nharmonyMcpProcesses\n77 com.example.demo\n"}
    ])json");
    static const FakeDeveco* observed = nullptr;
    const PortOwnerFunction lookup = [](uint16_t port) {
        PortOwner owner;
        owner.found = port == 5555;
        owner.processId = MatchingCalls(*observed, "hidumper") == 0 ? 71 : 72;
        owner.created = 100;
        return owner;
    };
    ToolRegistry registry;
    REQUIRE(RegisterWindowTools(registry, lookup));
    const String wait = R"({"windowId":62,"state":"focused","timeoutMs":0})";
    observed = &fake;
    const ToolResult changed = RunInSession(registry, "window_wait", wait, fake);
    const ToolResult stable = RunInSession(registry, "window_wait", wait, fake);
    observed = nullptr;
    CHECK(changed.IsError());
    CHECK(!DataOf(changed).GetBoolean("matched"));
    CHECK(!stable.IsError());
    CHECK(DataOf(stable).GetBoolean("matched"));
    CHECK_INTEGER(MatchingCalls(fake, "hidumper"), 2);
}

TEST_CASE(WindowMousePreservesRightButtonAcrossUnknownListener) {
    FakeDeveco fake("WindowMouseUnknownListener");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput","output":"harmonyMcpMouseExit=0\n"}
    ])json");
    static const FakeDeveco* observed = nullptr;
    static bool missed = false;
    const PortOwnerFunction lookup = [](uint16_t port) {
        // Only the first lookup after the right-button command loses the listener.
        if (!missed && MatchingCalls(*observed, "-d 1") != 0) {
            missed = true;
            return PortOwner();
        }
        PortOwner owner;
        owner.found = port == 5555;
        owner.processId = 71;
        owner.created = 100;
        return owner;
    };
    ToolRegistry registry;
    REQUIRE(RegisterWindowTools(registry, lookup));
    observed = &fake;
    missed = false;
    CHECK(RunInSession(registry, "mouse_down", R"({"x":7,"y":8,"button":"right"})", fake).IsError());
    CHECK(missed);
    CHECK_INTEGER(MatchingCalls(fake, "-d 1"), 1);
    CHECK(RunInSession(registry, "mouse_up", "{}", fake).IsError());
    const String drag = R"({"x":10,"y":8,"toX":20,"toY":15})";
    CHECK(RunInSession(registry, "mouse_drag", drag, fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M"), 1);
    CHECK(!RunInSession(registry, "mouse_up", R"({"x":12,"y":15})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "-m 12 15 -u 1"), 1);
    CHECK_INTEGER(MatchingCalls(fake, "-u 0"), 0);
    CHECK(!RunInSession(registry, "mouse_drag", drag, fake).IsError());
    observed = nullptr;
}

TEST_CASE(WindowEndSessionRechecksUnknownPositionWithoutMoving) {
    FakeDeveco fake("WindowMouseUnknownPosition");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput","output":"harmonyMcpMouseExit=0\n"}
    ])json");
    for (int attempt = 0; attempt < 2; ++attempt) {
        ToolRegistry registry;
        REQUIRE(RegisterWindowTools(registry, PointerOwner));
        pointerPid = 71;
        pointerCreated = 100;
        REQUIRE(!RunInSession(registry, "mouse_down", R"({"x":7,"y":8,"button":"right"})", fake).IsError());
        pointerPid = 0;
        CHECK(RunInSession(registry, "mouse_move", R"({"x":1,"y":2})", fake).IsError());
        pointerPid = 71;
        if (attempt != 0) {
            ++pointerCreated;
        }
        registry.EndSession(fake.Settings(), GetTickCount64() + 2000);
        CHECK_INTEGER(MatchingCalls(fake, "uinput -M -u 1"), 1);
        CHECK_INTEGER(MatchingCalls(fake, "-m 7 8 -u"), 0);
    }
}

TEST_CASE(WindowMouseForgetsReplacedLocalListener) {
    FakeDeveco fake("WindowMouseReplacedListener");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput","output":"harmonyMcpMouseExit=0\n"}
    ])json");
    ToolRegistry registry;
    REQUIRE(RegisterWindowTools(registry, PointerOwner));
    pointerPid = 71;
    pointerCreated = 100;
    const String down = R"({"x":7,"y":8,"button":"right"})";
    REQUIRE(!RunInSession(registry, "mouse_down", down, fake).IsError());
    pointerPid = 72;
    CHECK(RunInSession(registry, "mouse_up", "{}", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "-u 1"), 0);
    REQUIRE(!RunInSession(registry, "mouse_drag", R"({"x":10,"y":8,"toX":20,"toY":15})", fake).IsError());
    OwnedPointer<UndeliveredAction> rollback;
    REQUIRE(!RunInSession(registry, "mouse_down", down, fake, nullptr, nullptr, &rollback).IsError());
    REQUIRE(rollback.Get() != nullptr);
    ++pointerCreated;  // PID reused by a new process
    rollback->Run();
    rollback.Reset();
    CHECK_INTEGER(MatchingCalls(fake, "-u 1"), 0);
    CHECK(RunInSession(registry, "mouse_up", "{}", fake).IsError());
    REQUIRE(!RunInSession(registry, "mouse_drag", R"({"x":10,"y":8,"toX":20,"toY":15})", fake).IsError());
    pointerPid = 0;
    CHECK(RunInSession(registry, "mouse_down", down, fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "-d 1"), 2);
}

TEST_CASE(WindowFailedPressRollbackKeepsOnlyButton) {
    FakeDeveco fake("WindowFailedPressRollback");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerDevice\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput -M -m 7 8 -u 1","output":"harmonyMcpMouseExit=1\n"},
        {"match":"uinput","output":"harmonyMcpMouseExit=0\n"}
    ])json");
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    OwnedPointer<UndeliveredAction> rollback;
    REQUIRE(!RunInSession(registry, "mouse_down", R"({"x":7,"y":8,"button":"right"})", fake,
                          nullptr, nullptr, &rollback).IsError());
    REQUIRE(rollback.Get() != nullptr);
    rollback->Run();
    rollback.Reset();
    CHECK(RunInSession(registry, "mouse_up", "{}", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "-u 1"), 1);
    REQUIRE(!RunInSession(registry, "mouse_up", R"({"x":12,"y":15})", fake).IsError());
    CHECK_INTEGER(MatchingCalls(fake, "-m 12 15 -u 1"), 1);
}

TEST_CASE(WindowUndeliveredPressIsReleasedEvenWithBlockedOutput) {
    struct Sink final : MessageSink {
        Event blocked;
        Event release;
        bool fail = false;
        bool HasFailed() const noexcept override { return fail; }
        void WriteLine(const String&) override {
            blocked.Signal();
            release.Wait(6000);
        }
    };
    FakeDeveco fake("WindowUndeliveredPress");
    REQUIRE(fake.IsReady());
    Rules(fake);
    ToolRegistry registry;
    REQUIRE(RegisterTools(registry));
    ToolContext context;
    context.configuration = &fake.Settings();
    for (int mode = 0; mode < 3; ++mode) {
        Sink sink;
        sink.fail = mode == 1;
        ServerOptions options;
        options.maximumConcurrentCalls = 1;
        Server server(options, registry, context, sink);
        const char* down = R"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"mouse_down","arguments":{"x":7,"y":8,"button":"right"},"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}}}})";
        if (mode == 0) {
            server.ProcessMessage(R"({"jsonrpc":"2.0","id":3,"method":"initialize","params":{}})");
            REQUIRE(sink.blocked.Wait(2000));
        }
        const size_t before = MatchingCalls(fake, "uinput -M -m 7 8 -u 1");
        server.ProcessMessage(down);
        if (mode == 0) {
            Event pause;
            for (int i = 0; i < 80 && MatchingCalls(fake, "-d 1") == 0; ++i) {
                pause.Wait(25);
            }
            pause.Wait(100);
            server.ProcessMessage(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":6}})");
            for (int i = 0; i < 80 && MatchingCalls(fake, "-u 1") == 0; ++i) {
                pause.Wait(25);
            }
            CHECK_INTEGER(MatchingCalls(fake, "-u 1"), 1);
            server.ProcessMessage(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"window_list","arguments":{}}})");
            for (int i = 0; i < 80 && MatchingCalls(fake, "hidumper") == 0; ++i) {
                pause.Wait(25);
            }
            CHECK_INTEGER(MatchingCalls(fake, "hidumper"), 1);
        } else {
            REQUIRE(sink.blocked.Wait(2000));
            if (mode == 2) {
                // The press response itself is inside WriteLine, no longer queued.
                server.ProcessMessage(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":6}})");
                Event pause;
                for (int i = 0; i < 100 && MatchingCalls(fake, "-u 1") == before; ++i) {
                    pause.Wait(20);
                }
                CHECK_INTEGER(MatchingCalls(fake, "-u 1"), before + 1);
            }
        }
        sink.release.Signal();
        REQUIRE(server.WaitForIdle(4000));
        CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 7 8 -u 1"), before + 1);
        CHECK(RunInSession(registry, "mouse_up", "{}", fake).IsError());
        CHECK_INTEGER(MatchingCalls(fake, "-u 0"), 0);
    }
}

TEST_CASE(WindowMouseCancelledDragReleasesButton) {
    FakeDeveco fake("WindowMouseCancelledDragReleasesButton");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([
        {"match":"list targets","output":"pointerD\t\tUSB\tConnected\tlocalhost\thdc\n"},
        {"match":"uinput -M -g","delayMilliseconds":5000,"output":"harmonyMcpMouseExit=0\n"},
        {"match":"uinput","output":"harmonyMcpMouseExit=0\n"}
    ])json");
    DragCall call;
    call.fake = &fake;
    Thread drag;
    REQUIRE(drag.Start(RunDelayedDrag, &call));
    for (int i = 0; i < 150 && MatchingCalls(fake, "uinput -M -g") == 0; ++i) {
        if (drag.Wait(20)) {
            break;
        }
    }
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -g"), 1);
    call.stop.Signal();
    CHECK(drag.Wait(4000));
    drag.Join();
    CHECK(call.result.IsError());
    CHECK_INTEGER(MatchingCalls(fake, "uinput -M -m 12 13 -u 0"), 1);
}

}  // namespace HarmonyMcp
