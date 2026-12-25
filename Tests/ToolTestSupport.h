#pragma once

#include "App/Configuration.h"
#include "App/JobManager.h"
#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "FakeDeveco.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

// Checks the arguments against the schema of the tool like the server does, then executes the tool.
// Invalid arguments give a failure that starts with "schema: ". configuration and jobs may be nullptr.
ToolResult CallTool(OwnedPointer<Tool> tool, const char* argumentsText, const Configuration* configuration, JobManager* jobs);
JsonValue DataOf(const ToolResult& toolResult);            // structuredContent, null when missing
String TextOf(const ToolResult& toolResult);               // text of the first content item
String CallLine(const JsonValue& calls, size_t index);     // member "line" of a recorded call, empty when out of range
// Writes a project with the module "entry" and the product "default" below the project root. Empty on failure.
String CreateSampleProject(FakeDeveco& fake, const char* directoryName);

}  // namespace HarmonyMcp
