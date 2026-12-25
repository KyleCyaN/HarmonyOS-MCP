#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateLogReadTool();
OwnedPointer<Tool> CreateCrashReadTool();

}  // namespace HarmonyMcp
