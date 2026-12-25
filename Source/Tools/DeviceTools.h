#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateDeviceListTool();
OwnedPointer<Tool> CreateDeviceConnectTool();
OwnedPointer<Tool> CreateDeviceInfoTool();

}  // namespace HarmonyMcp
