#pragma once

#include "Core/Array.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

int64_t FindKeyCode(const String& name) noexcept;     // key code of a name like "Ctrl", "A", "F5", "Enter"; -1 when unknown; ignores ASCII case
OwnedPointer<Tool> CreateUiActionTool();

}  // namespace HarmonyMcp
