#pragma once

#include "Core/Memory.h"
#include "Core/String.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

String MakeIconImage();                 // bytes of a PNG file, 216 x 216
OwnedPointer<Tool> CreateProjectCreateTool();

}  // namespace HarmonyMcp
