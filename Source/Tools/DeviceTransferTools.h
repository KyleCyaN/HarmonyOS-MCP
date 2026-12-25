#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateDeviceFileTool();
OwnedPointer<Tool> CreateDeviceForwardTool();
OwnedPointer<Tool> CreateDeviceShellTool();

}  // namespace HarmonyMcp
