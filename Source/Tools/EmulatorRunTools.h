#pragma once

#include "Core/Memory.h"
#include "Core/PortOwner.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateEmulatorStartTool(PortOwnerFunction findOwner = FindPortOwner);
OwnedPointer<Tool> CreateEmulatorStopTool();
OwnedPointer<Tool> CreateEmulatorStopTool(PortOwnerFunction findOwner);
OwnedPointer<Tool> CreateEmulatorSimulateTool();
OwnedPointer<Tool> CreateEmulatorSimulateTool(PortOwnerFunction findOwner);

}  // namespace HarmonyMcp
