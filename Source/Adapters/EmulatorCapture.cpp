#include "Adapters/EmulatorCapture.h"
#include "Adapters/EmulatorGraphics.h"

#include "Core/Path.h"
#include "Core/PortOwner.h"
#include "Core/Process.h"
#include "Core/WideString.h"

#include <string.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

// Offset zero is control data. GDI writes only the aligned pixel region.
// Both events are auto-reset; the reader acknowledges a completed frame by
// requesting the next one only after copying its pixels.
struct FrameReceipt {
    uint32_t sequence;
    uint32_t graphics;
};
constexpr DWORD pixelOffset = 64;
static_assert(sizeof(FrameReceipt) <= pixelOffset);

class DpiScope {
public:
    DpiScope() : old(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {}
    bool Ready() const { return old != nullptr; }
    ~DpiScope() {
        if (old) {
            SetThreadDpiAwarenessContext(old);
        }
    }
private:
    DPI_AWARENESS_CONTEXT old;
};

struct Search {
    HWND match = nullptr;
    DWORD pid = 0;
    unsigned count = 0;
};

bool ClientOf(HWND handle, DWORD owner, RECT& rect) {
    DWORD pid = 0;
    return handle && GetWindowThreadProcessId(handle, &pid) && pid == owner &&
        IsWindowVisible(handle) && !IsIconic(handle) && !GetWindow(handle, GW_OWNER) &&
        GetClientRect(handle, &rect) && rect.right >= 320 && rect.bottom >= 240;
}

BOOL CALLBACK Inspect(HWND handle, LPARAM parameter) {
    auto& search = *reinterpret_cast<Search*>(parameter);
    RECT rect = {};
    if (ClientOf(handle, search.pid, rect)) {
        search.match = handle;
        ++search.count;
    }
    return TRUE;
}

BITMAPINFO MakeInfo(int width, int height) {
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    return info;
}

// Only send our own short diagnostic, never a path or a command line.
int FrameError(const String& message) {
    HANDLE sink = GetStdHandle(STD_ERROR_HANDLE);
    if (GetFileType(sink) == FILE_TYPE_PIPE) {
        const String detail = String("Emulator frame: ") + message;
        DWORD written = 0;
        WriteFile(sink, detail.Data(), static_cast<DWORD>(detail.Length()), &written, nullptr);
    }
    return 1;
}

HANDLE InheritedHandle(const String& value) {
    int64_t id = 0;
    if (!value.ParseInteger(id) || id <= 0 || static_cast<uint64_t>(id) > UINTPTR_MAX) {
        return nullptr;
    }
    HANDLE handle = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(id));
    DWORD flags = 0;
    return GetHandleInformation(handle, &flags) && (flags & HANDLE_FLAG_INHERIT) ? handle : nullptr;
}

}  // namespace

bool FrameWait::WaitForResponse(void* window) {
    // A busy emulator may not dispatch WM_NULL for several hundred ms. Do
    // not introduce a second, shorter failure threshold inside the child.
    DWORD_PTR response = 0;
    return SendMessageTimeoutW(static_cast<HWND>(window), WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,
                               maximumMilliseconds, &response) != 0;
}

// Exactly one worker, one anonymous pixel buffer and one outstanding request
// per sampling job. The worker never receives a destination path. RunProcess
// confines PrintWindow to a kill-on-close job, even if it blocks indefinitely.
class EmulatorCapture::Worker {
public:
    ~Worker() {
        // Let an idle worker release its graphics session. A blocked worker
        // still cannot prevent cancellation and job-object teardown.
        if (monitor.Handle() && handles[3] && SetEvent(handles[3]) && !aborted) {
            monitor.Wait(80);
        }
        shutdown.Signal();
        monitor.Join();
        if (view) {
            UnmapViewOfFile(view);
        }
        for (HANDLE handle : handles) {
            if (handle) {
                CloseHandle(handle);
            }
        }
    }

    bool Start(const EmulatorCapture& capture, String& problem) {
        wchar_t path[32768];
        const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
        if (!length || length >= 32768) {
            problem = "Cannot locate the emulator capture helper.";
            return false;
        }
        const DWORD bytes = static_cast<DWORD>(capture.width * capture.height * 4);
        SECURITY_ATTRIBUTES security = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
        handles[0] = CreateFileMappingW(INVALID_HANDLE_VALUE, &security, PAGE_READWRITE, 0, pixelOffset + bytes, nullptr);
        handles[1] = CreateEventW(&security, FALSE, FALSE, nullptr);
        handles[2] = CreateEventW(&security, FALSE, FALSE, nullptr);
        handles[3] = CreateEventW(&security, TRUE, FALSE, nullptr);
        if (handles[0]) {
            view = MapViewOfFile(handles[0], FILE_MAP_READ, 0, 0, pixelOffset + bytes);
        }
        if (!view || !handles[1] || !handles[2] || !handles[3]) {
            problem = "Cannot allocate the isolated emulator capture channel.";
            return false;
        }

        request.program = WideToUtf8(path, length);
        request.arguments.Push("--internal-capture-worker");
        request.arguments.Push(capture.program);
        request.arguments.Push(capture.device);
        request.arguments.Push(String::FromInteger(capture.owner));
        request.arguments.Push(String::FromInteger(reinterpret_cast<intptr_t>(capture.window)));
        request.arguments.Push(String::FromInteger(capture.width));
        request.arguments.Push(String::FromInteger(capture.height));
        for (HANDLE handle : handles) {
            request.inheritedHandles.Push(handle);
            request.arguments.Push(String::FromInteger(reinterpret_cast<intptr_t>(handle)));
        }
        request.arguments.Push(capture.useGraphics ? "auto" : "gdi");
        request.cancelEvent = shutdown.Handle();
        request.timeoutMilliseconds = 40000; // 30 s sampling limit plus startup and teardown.
        request.maximumOutputBytes = 1024;
        if (!monitor.Start(Supervise, this)) {
            problem = "Cannot supervise the emulator capture helper.";
            return false;
        }
        return true;
    }

    bool Read(const Event& stop, uint64_t deadline, String& problem, bool& budgetUsed) {
        const uint64_t now = GetTickCount64();
        const FrameWait wait(deadline > now ? deadline - now : 0);
        if (wait.milliseconds == 0) {
            budgetUsed = true;
            problem = "Timed out capturing emulator frame.";
            return false;
        }
        if (stop.IsSignaled() || !SetEvent(handles[1])) {
            problem = stop.IsSignaled() ? "Emulator capture cancelled." : "Cannot request emulator frame.";
            return false;
        }
        HANDLE events[] = {stop.Handle(), monitor.Handle(), handles[2]};
        const DWORD outcome = WaitForMultipleObjects(3, events, FALSE, wait.milliseconds);
        if (outcome == WAIT_OBJECT_0 + 2) {
            FrameReceipt receipt = {};
            memcpy(&receipt, view, sizeof(receipt));
            if (receipt.sequence != ++sequence || receipt.graphics > 1) {
                problem = "Unexpected emulator frame sequence.";
                return false;
            }
            graphicsFrame = receipt.graphics != 0;
            return true;
        }
        aborted = true;
        if (outcome == WAIT_TIMEOUT) {
            budgetUsed = wait.usesRemainingBudget;
            problem = String::Format("Timed out capturing emulator frame after %u ms.", wait.milliseconds);
        } else if (outcome == WAIT_OBJECT_0) {
            problem = "Emulator capture cancelled.";
        } else if (outcome == WAIT_OBJECT_0 + 1) {
            monitor.Join();
            if (result.status != ProcessStatus::Completed || result.systemError) {
                problem = String::Format("Emulator capture helper failed (Windows error %u).", result.systemError);
            } else {
                problem = result.exitCode == 1 && result.errorOutput.StartsWith("Emulator frame: ") ?
                    result.errorOutput.Substring(0, 256) :
                    String::Format("Emulator capture helper exited with code %u.", result.exitCode);
            }
        } else {
            problem = "Failed to wait for the emulator capture helper.";
        }
        return false;
    }

    const char* Pixels() const { return static_cast<const char*>(view) + pixelOffset; }
    bool GraphicsFrame() const { return graphicsFrame; }
private:
    static void Supervise(void* context) {
        Worker& self = *static_cast<Worker*>(context);
        self.result = RunProcess(self.request);
    }
    uint32_t sequence = 0;
    bool graphicsFrame = false;
    bool aborted = false;
    HANDLE handles[4] = {}; // section, request, completion, graceful exit
    void* view = nullptr;
    ProcessRequest request;
    ProcessResult result;
    Event shutdown;
    Thread monitor;
};

EmulatorCapture::EmulatorCapture() = default;

EmulatorCapture::~EmulatorCapture() {
    Close();
}

void EmulatorCapture::Close() noexcept {
    worker.Reset();
    graphics.Reset();
    if (previous && memory) {
        SelectObject(static_cast<HDC>(memory), previous);
    }
    if (memory) {
        DeleteDC(static_cast<HDC>(memory));
    }
    if (bitmap) {
        DeleteObject(bitmap);
    }
    if (process) {
        CloseHandle(process);
    }
    previous = memory = bitmap = pixels = window = process = nullptr;
    width = height = 0;
    owner = 0;
    port = 0;
}

bool EmulatorCapture::Open(const String& executable, const String& serial, String& problem, bool accelerate) {
    Close();
    problem.Clear();
    const String prefix("127.0.0.1:");
    int64_t number = 0;
    if (!serial.StartsWith(prefix) || !serial.Substring(prefix.Length()).ParseInteger(number) ||
        number < 1 || number > 65535 || serial != prefix + String::FromInteger(number)) {
        problem = "Expected a local emulator serial in the form 127.0.0.1:port.";
        return false;
    }
    port = static_cast<uint16_t>(number);
    owner = LoopbackListenerPid(port);
    if (owner) {
        process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, owner);
    }
    wchar_t path[4096];
    DWORD length = 4096;
    if (!process || !QueryFullProcessImageNameW(process, 0, path, &length) ||
        !SamePath(ResolveRealPath(WideToUtf8(path, length)), ResolveRealPath(executable))) {
        Close();
        problem = "Cannot verify the selected device's listener as the configured emulator. Use source=device.";
        return false;
    }

    DpiScope dpi;
    Search search;
    search.pid = owner;
    if (!dpi.Ready() || !EnumWindows(Inspect, reinterpret_cast<LPARAM>(&search)) || search.count != 1) {
        Close();
        problem = "Show one non-minimized client window for the selected emulator, or use source=device.";
        return false;
    }
    RECT rect = {};
    if (!ClientOf(search.match, owner, rect) || static_cast<int64_t>(rect.right) * rect.bottom > 16000000) {
        Close();
        problem = "Invalid emulator client dimensions.";
        return false;
    }
    width = rect.right;
    height = rect.bottom;
    useGraphics = accelerate;
    program = executable;
    device = serial;
    window = search.match;
    return true;
}

bool EmulatorCapture::SameClient() const {
    RECT rect = {};
    return window && WaitForSingleObject(process, 0) == WAIT_TIMEOUT &&
        ClientOf(static_cast<HWND>(window), owner, rect) && rect.right == width && rect.bottom == height;
}

bool EmulatorCapture::StillSelected() const {
    return SameClient() && LoopbackListenerPid(port) == owner;
}

bool EmulatorCapture::Grab(String& bmp, String& problem, const Event& stop, uint64_t deadline, bool& budgetUsed) {
    budgetUsed = false;
    bmp.Clear();
    problem.Clear();
    DpiScope dpi;
    if (!dpi.Ready() || !StillSelected()) {
        problem = "The selected emulator is no longer available.";
        return false;
    }
    if (!worker) {
        worker.Reset(new Worker());
        if (!worker->Start(*this, problem)) {
            worker.Reset();
            return false;
        }
    }
    const bool captured = worker->Read(stop, deadline, problem, budgetUsed);
    const bool selected = StillSelected();
    if (!captured || !selected || stop.IsSignaled()) {
        // Never accept a delayed response as the next frame.
        worker.Reset();
        if (!selected || stop.IsSignaled()) {
            budgetUsed = false;
            problem = stop.IsSignaled() ? "Emulator capture cancelled." :
                "The emulator closed, changed owner, was hidden or resized during capture.";
        }
        return false;
    }

    // Construct the header from pinned dimensions, never from child-supplied
    // lengths. The worker is idle until the next request.
    const BITMAPINFO info = MakeInfo(width, height);
    const DWORD bytes = static_cast<DWORD>(width * height * 4);
    BITMAPFILEHEADER header = {};
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
    header.bfSize = header.bfOffBits + bytes;
    bmp.Reserve(header.bfSize);
    bmp.Append(reinterpret_cast<const char*>(&header), sizeof(header));
    bmp.Append(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(BITMAPINFOHEADER));
    bmp.Append(worker->Pixels(), bytes);
    usedGraphics = worker->GraphicsFrame();
    return true;
}

int EmulatorCapture::RunWorker(const Array<String>& args) {
    if (args.Count() != 12 || (args[11] != "auto" && args[11] != "gdi") ||
        GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_PIPE) {
        return 1;
    }
    HANDLE mapping = InheritedHandle(args[7]);
    HANDLE next = InheritedHandle(args[8]);
    HANDLE ready = InheritedHandle(args[9]);
    HANDLE done = InheritedHandle(args[10]);
    if (!mapping || !next || !ready || !done || done == mapping || done == next || done == ready ||
        mapping == next || mapping == ready || next == ready) {
        return FrameError("Invalid capture channel.");
    }
    DpiScope dpi;
    EmulatorCapture capture;
    String problem;
    if (!dpi.Ready() || !capture.Open(args[1], args[2], problem)) {
        return FrameError(problem);
    }
    if (args[3] != String::FromInteger(capture.owner) ||
        args[4] != String::FromInteger(reinterpret_cast<intptr_t>(capture.window)) ||
        args[5] != String::FromInteger(capture.width) || args[6] != String::FromInteger(capture.height)) {
        return FrameError("The selected emulator window changed.");
    }
    struct ReceiptView {
        void* address;
        ~ReceiptView() {
            if (address) {
                UnmapViewOfFile(address);
            }
        }
    } receipt = { MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(FrameReceipt)) };
    if (!receipt.address) {
        return FrameError("Invalid emulator frame mapping.");
    }
    uint32_t sequence = 0;
    if (!capture.PrepareBuffer(mapping, problem)) {
        return FrameError(problem);
    }
    if (args[11] == "auto") {
        capture.graphics.Reset(new EmulatorGraphics());
        if (!capture.StillSelected()) {
            return FrameError("Cannot start capture for the selected emulator.");
        }
        capture.graphics->Open(capture.window, capture.owner, capture.width, capture.height);
    }
    HANDLE commands[] = {done, next};
    for (;;) {
        const DWORD command = WaitForMultipleObjects(2, commands, FALSE, 35000);
        if (command == WAIT_OBJECT_0) {
            return 0;
        }
        if (command != WAIT_OBJECT_0 + 1) {
            return FrameError("Capture channel idle or closed.");
        }
        if (!capture.Draw(problem)) {
            return FrameError(problem);
        }
        const FrameReceipt complete = { ++sequence, capture.UsedGraphics() ? 1U : 0U };
        memcpy(receipt.address, &complete, sizeof(complete));
        if (!SetEvent(ready)) {
            return FrameError("Cannot signal emulator frame completion.");
        }
    }
}

bool EmulatorCapture::PrepareBuffer(void* mapping, String& problem) {
    const BITMAPINFO info = MakeInfo(width, height);
    HDC dc = CreateCompatibleDC(nullptr);
    memory = dc;
    if (dc) {
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, mapping, pixelOffset);
    }
    if (bitmap && pixels) {
        previous = SelectObject(dc, bitmap);
    }
    if (!previous || previous == HGDI_ERROR) {
        previous = nullptr;
        Close();
        problem = "Could not allocate the emulator frame buffer.";
        return false;
    }
    return true;
}

bool EmulatorCapture::Draw(String& problem) {
    usedGraphics = false;
    HWND handle = static_cast<HWND>(window);
    Search search;
    search.pid = owner;
    if (!SameClient() || !EnumWindows(Inspect, reinterpret_cast<LPARAM>(&search)) ||
        search.count != 1 || search.match != handle) {
        problem = "Emulator window unavailable or ambiguous.";
        return false;
    }
    if (!FrameWait::WaitForResponse(handle)) {
        problem = "Emulator did not respond to WM_NULL or the window closed.";
        return false;
    }
    // The target can change while the emulator is servicing the probe.
    if (!StillSelected()) {
        problem = "Emulator window changed during the responsiveness check.";
        return false;
    }
    const DWORD bytes = static_cast<DWORD>(width * height * 4);
    if (graphics) {
        const GraphicsResult result = graphics->Read(pixels);
        if (result == GraphicsResult::Rejected) {
            problem = "The emulator graphics surface changed or became unavailable.";
            return false;
        }
        if (result == GraphicsResult::Frame) {
            usedGraphics = true;
            if (!SameClient()) {
                problem = "Emulator window changed while reading graphics frame.";
                return false;
            }
            return true;
        }
    }
    memset(pixels, 0, bytes);
    if (!PrintWindow(handle, static_cast<HDC>(memory), PW_CLIENTONLY | 2U) || !GdiFlush()) {
        problem = "PrintWindow or GdiFlush failed for the emulator client.";
        return false;
    }
    if (graphics) {
        graphics->MarkDrawn();
    }
    if (!SameClient()) {
        problem = "Emulator window changed while drawing the frame.";
        return false;
    }
    return true;
}

}  // namespace HarmonyMcp
