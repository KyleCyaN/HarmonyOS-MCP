#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateEmulatorStartTool();
OwnedPointer<Tool> CreateEmulatorStopTool();
OwnedPointer<Tool> CreateEmulatorSimulateTool();

}  // namespace HarmonyMcp
