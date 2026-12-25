#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateUiTreeTool();
OwnedPointer<Tool> CreateUiScreenshotTool();
OwnedPointer<Tool> CreateUiWaitTool();

}  // namespace HarmonyMcp
