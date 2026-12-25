#pragma once

#include "Adapters/DocsClient.h"
#include "Core/Memory.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

// transport is for tests; it must outlive the tool.
OwnedPointer<Tool> CreateDocsSearchTool(const DocsTransport* transport = nullptr);
// transport is for tests; it must outlive the tool.
OwnedPointer<Tool> CreateDocsReadTool(const DocsTransport* transport = nullptr);

}  // namespace HarmonyMcp
