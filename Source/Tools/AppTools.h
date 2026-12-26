#pragma once

#include "Core/Memory.h"
#include "Core/PortOwner.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateAppInstallTool();
OwnedPointer<Tool> CreateAppInstallTool(PortOwnerFunction lookup);
OwnedPointer<Tool> CreateAppUninstallTool();
OwnedPointer<Tool> CreateAppUninstallTool(PortOwnerFunction lookup);
OwnedPointer<Tool> CreateAppLaunchTool();
OwnedPointer<Tool> CreateAppLaunchTool(PortOwnerFunction lookup);
OwnedPointer<Tool> CreateAppStopTool();
OwnedPointer<Tool> CreateAppStopTool(PortOwnerFunction lookup);
OwnedPointer<Tool> CreateAppInfoTool();

}  // namespace HarmonyMcp
