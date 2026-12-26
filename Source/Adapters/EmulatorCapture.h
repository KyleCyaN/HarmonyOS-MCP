#pragma once

#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

// A short last wait uses the entire sampling budget. A capped per-frame wait does not.
struct FrameWait {
    explicit FrameWait(uint64_t remaining)
        : milliseconds(remaining < 2500 ? static_cast<uint32_t>(remaining) : 2500),
          usesRemainingBudget(remaining <= 2500) {}
    uint32_t milliseconds;
    bool usesRemainingBudget;
};

// Capture only the selected local emulator's client area. No desktop fallback.
class EmulatorCapture {
public:
    EmulatorCapture() = default;
    EmulatorCapture(const EmulatorCapture&) = delete;
    EmulatorCapture& operator=(const EmulatorCapture&) = delete;
    ~EmulatorCapture();
    bool Open(const String& executable, const String& serial, String& problem);
    bool Grab(String& bmp, String& problem, const Event& stop, uint64_t deadline, bool& budgetUsed);
    static int WriteFrame(const String& executable, const String& serial, const String& pid, const String& target);
    int Width() const { return width; }
    int Height() const { return height; }
private:
    void Close() noexcept;
    bool Draw(String& bmp, String& problem);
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

