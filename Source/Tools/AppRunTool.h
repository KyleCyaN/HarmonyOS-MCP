#pragma once

#include "Core/Memory.h"
#include "Core/PortOwner.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateAppRunTool(PortOwnerFunction lookup = FindPortOwner);

}  // namespace HarmonyMcp
