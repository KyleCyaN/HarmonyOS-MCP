#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateEmulatorListTool();
OwnedPointer<Tool> CreateEmulatorCreateTool();
OwnedPointer<Tool> CreateEmulatorDeleteTool();
OwnedPointer<Tool> CreateEmulatorImageInstallTool();

}  // namespace HarmonyMcp
