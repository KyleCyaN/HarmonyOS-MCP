#pragma once

#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

// A short last wait uses the entire sampling budget. A capped per-frame wait does not.
struct FrameWait {
    static constexpr uint32_t maximumMilliseconds = 2500;
    // Used only in the disposable child. The parent enforces the shorter job deadline.
    static bool WaitForResponse(void* window);

    explicit FrameWait(uint64_t remaining)
        : milliseconds(remaining < maximumMilliseconds ? static_cast<uint32_t>(remaining) : maximumMilliseconds),
          usesRemainingBudget(remaining <= maximumMilliseconds) {}
    uint32_t milliseconds;
    bool usesRemainingBudget;
};

// Capture only the selected local emulator's client area. No desktop fallback.
class EmulatorCapture {
public:
    EmulatorCapture();
    EmulatorCapture(const EmulatorCapture&) = delete;
    EmulatorCapture& operator=(const EmulatorCapture&) = delete;
    ~EmulatorCapture();
    bool Open(const String& executable, const String& serial, String& problem, bool accelerate = false);
    bool Grab(String& bmp, String& problem, const Event& stop, uint64_t deadline, bool& budgetUsed);
    static int RunWorker(const Array<String>& arguments);
    bool UsedGraphics() const { return usedGraphics; }
    int Width() const { return width; }
    int Height() const { return height; }
private:
    void Close() noexcept;
    bool SameClient() const;
    bool StillSelected() const;
    bool PrepareBuffer(void* mapping, String& problem);
    bool Draw(String& problem);
    class Worker;
    OwnedPointer<class EmulatorGraphics> graphics;
    bool useGraphics = false;
    bool usedGraphics = false;
    OwnedPointer<Worker> worker;
    String program;
    String device;
    void* process = nullptr;
    void* window = nullptr;
    void* memory = nullptr;
    void* bitmap = nullptr;
    void* previous = nullptr;
    void* pixels = nullptr;
    unsigned long owner = 0;
    uint16_t port = 0;
    int width = 0;
    int height = 0;
};

}  // namespace HarmonyMcp

