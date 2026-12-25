#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateAppInstallTool();
OwnedPointer<Tool> CreateAppUninstallTool();
OwnedPointer<Tool> CreateAppLaunchTool();
OwnedPointer<Tool> CreateAppStopTool();
OwnedPointer<Tool> CreateAppInfoTool();

}  // namespace HarmonyMcp
