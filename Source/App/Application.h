#pragma once

#include "App/Configuration.h"
#include "Core/Array.h"
#include "Core/String.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

struct ApplicationOptions {
    String configurationFile;           // empty: not given
    bool showVersion = false;
    bool showHelp = false;
};

// arguments does not contain the program name. False and a message in problem for unknown or incomplete arguments.
bool ParseCommandLine(const Array<String>& arguments, ApplicationOptions& options, String& problem);
String HelpText();
bool RegisterTools(ToolRegistry& registry);   // false when a tool cannot be added
// Serves MCP messages until inputHandle ends. Both parameters are Windows handles; they are not closed. Returns the exit code.
int RunApplication(const Configuration& configuration, void* inputHandle, void* outputHandle);

}  // namespace HarmonyMcp
