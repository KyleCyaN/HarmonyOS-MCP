#pragma once

#include "Core/FileSystem.h"
#include "Core/PortOwner.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

using CaptureWriter = decltype(&WriteWholeFile);
bool RegisterWindowTools(ToolRegistry& registry, PortOwnerFunction lookup = FindPortOwner,
                         CaptureWriter writer = WriteWholeFile);

}  // namespace HarmonyMcp

