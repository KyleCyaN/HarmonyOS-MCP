#pragma once

#include "Core/Memory.h"
#include "Core/PortOwner.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateTestRunTool(PortOwnerFunction findOwner = FindPortOwner);

}  // namespace HarmonyMcp
