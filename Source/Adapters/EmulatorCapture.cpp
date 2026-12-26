#include "Adapters/EmulatorCapture.h"

#include "Core/Path.h"
#include "Core/PortOwner.h"
#include "Core/Process.h"
#include "Core/WideString.h"

#include <string.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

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

}  // namespace

EmulatorCapture::~EmulatorCapture() {
    Close();
}

void EmulatorCapture::Close() noexcept {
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

bool EmulatorCapture::Open(const String& executable, const String& serial, String& problem) {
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
    program = executable;
    device = serial;
    window = search.match;
    return true;
}

// PrintWindow can block even after a successful WM_NULL probe. Confine GDI
// and the blocking call to a one-frame child in RunProcess's kill-on-close job.
bool EmulatorCapture::Grab(String& bmp, String& problem, const Event& stop, uint64_t deadline, bool& budgetUsed) {
    budgetUsed = false;
    bmp.Clear();
    problem.Clear();
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
    RECT rect = {};
    DpiScope dpi;
    if (!length || length >= 32768 || !window || !dpi.Ready() || WaitForSingleObject(process, 0) != WAIT_TIMEOUT ||
        !ClientOf(static_cast<HWND>(window), owner, rect) || rect.right != width || rect.bottom != height ||
        LoopbackListenerPid(port) != owner) {
        problem = "The selected emulator is no longer available.";
        return false;
    }
    ProcessRequest request;
    request.program = WideToUtf8(path, length);
    request.arguments.Push("--internal-capture-frame");
    request.arguments.Push(program);
    request.arguments.Push(device);
    request.arguments.Push(String::FromInteger(owner));
    request.arguments.Push(String::FromInteger(reinterpret_cast<intptr_t>(window)));
    request.cancelEvent = stop.Handle();
    request.maximumOutputBytes = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + static_cast<size_t>(width) * height * 4;
    const uint64_t now = GetTickCount64();
    const FrameWait wait(deadline > now ? deadline - now : 0);
    if (wait.milliseconds == 0) {
        budgetUsed = true;
        problem = "Timed out capturing emulator frame.";
        return false;
    }
    request.timeoutMilliseconds = wait.milliseconds;
    ProcessResult result = RunProcess(request);
    if (result.status == ProcessStatus::TimedOut) {
        budgetUsed = wait.usesRemainingBudget;
        problem = "Timed out capturing emulator frame.";
        return false;
    }
    if (result.status != ProcessStatus::Completed || result.exitCode || result.outputTruncated ||
        result.output.Length() != request.maximumOutputBytes || !result.output.StartsWith("BM") ||
        WaitForSingleObject(process, 0) != WAIT_TIMEOUT || !ClientOf(static_cast<HWND>(window), owner, rect) ||
        rect.right != width || rect.bottom != height || LoopbackListenerPid(port) != owner) {
        problem = "Could not capture the selected emulator client reliably.";
        return false;
    }
    bmp = Move(result.output);
    return true;
}

int EmulatorCapture::WriteFrame(const String& executable, const String& serial, const String& pid, const String& target) {
    EmulatorCapture capture;
    String bmp;
    String problem;
    HANDLE sink = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetFileType(sink) != FILE_TYPE_PIPE || !capture.Open(executable, serial, problem) ||
        pid != String::FromInteger(capture.owner) || target != String::FromInteger(reinterpret_cast<intptr_t>(capture.window)) ||
        !capture.Draw(bmp, problem)) {
        return 1;
    }
    DWORD written = 0;
    return WriteFile(sink, bmp.Data(), static_cast<DWORD>(bmp.Length()), &written, nullptr) && written == bmp.Length() ? 0 : 1;
}

bool EmulatorCapture::Draw(String& bmp, String& problem) {
    DpiScope dpi;
    if (!dpi.Ready()) {
        return false;
    }
    const BITMAPINFO info = MakeInfo(width, height);
    HDC dc = CreateCompatibleDC(nullptr);
    memory = dc;
    if (dc) {
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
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
    HWND handle = static_cast<HWND>(window);
    RECT rect = {};
    DWORD_PTR response = 0;
    bmp.Clear();
    problem.Clear();
    // The held process handle detects exits even if Windows subsequently reuses the PID.
    if (!handle || !dpi.Ready() || WaitForSingleObject(process, 0) != WAIT_TIMEOUT ||
        LoopbackListenerPid(port) != owner || !ClientOf(handle, owner, rect) ||
        rect.right != width || rect.bottom != height ||
        !SendMessageTimeoutW(handle, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 250, &response)) {
        problem = "The emulator changed, was hidden, resized, closed or became unresponsive.";
        return false;
    }
    const DWORD bytes = static_cast<DWORD>(width * height * 4);
    memset(pixels, 0, bytes);
    if (!PrintWindow(handle, static_cast<HDC>(memory), PW_CLIENTONLY | 2U) || !GdiFlush() ||
        !ClientOf(handle, owner, rect) || rect.right != width || rect.bottom != height ||
        WaitForSingleObject(process, 0) != WAIT_TIMEOUT) {
        problem = "Could not capture the selected emulator client reliably.";
        return false;
    }
    BITMAPFILEHEADER header = {};
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
    header.bfSize = header.bfOffBits + bytes;
    bmp.Reserve(header.bfSize);
    bmp.Append(reinterpret_cast<const char*>(&header), sizeof(header));
    bmp.Append(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(BITMAPINFOHEADER));
    bmp.Append(static_cast<const char*>(pixels), bytes);
    return true;
}

}  // namespace HarmonyMcp

