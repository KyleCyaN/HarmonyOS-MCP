#pragma once

#include "Core/Memory.h"

namespace HarmonyMcp {

// A fresh compositor frame, no update, or an unsafe change to the target.
enum class GraphicsResult { Frame, Idle, Rejected };

class EmulatorGraphics {
public:
    EmulatorGraphics();
    ~EmulatorGraphics();
    EmulatorGraphics(const EmulatorGraphics&) = delete;
    EmulatorGraphics& operator=(const EmulatorGraphics&) = delete;

    // Only for the capture worker's pinned HWND. Unsupported systems stay on PrintWindow.
    void Open(void* window, unsigned long owner, int width, int height);
    GraphicsResult Read(void* pixels);
    void MarkDrawn();

private:
    class State;
    OwnedPointer<State> state;
};

}  // namespace HarmonyMcp
