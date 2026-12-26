#pragma once

#include "Core/Memory.h"
#include "Core/PortOwner.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {


// findPortOwner is replaced in tests; nullptr: FindPortOwner.
OwnedPointer<Tool> CreateI18nScreenshotsTool(PortOwnerFunction findPortOwner = nullptr);

}  // namespace HarmonyMcp
