#pragma once

#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

OwnedPointer<Tool> CreateProjectInfoTool();
OwnedPointer<Tool> CreateProjectDependenciesTool();
OwnedPointer<Tool> CreateProjectCleanTool();
OwnedPointer<Tool> CreateProjectLintTool();

}  // namespace HarmonyMcp
