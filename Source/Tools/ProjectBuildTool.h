#pragma once

#include "Adapters/BuildTools.h"
#include "App/Configuration.h"
#include "App/JobManager.h"
#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Core/Thread.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

struct BuildSettings {
    String projectDirectory;
    String kind = "hap";                // "hap", "hsp", "har" or "app"
    String moduleName;                  // empty: every module that fits the kind
    String targetName = "default";
    String productName = "default";
    String mode = "debug";              // "debug" or "release"
    bool installDependencies = false;
    size_t problemLimit = 50;
};

// Runs ohpm (when asked for) and hvigor. Returns true when the build succeeded.
// result has the members succeeded, kind, mode, product, duration, errorCount, warningCount, problems, artifacts and problem.
bool RunBuild(const Configuration& configuration, const BuildSettings& settings, const Event& cancellation, JobProgress& progress, JsonValue& result);
Array<String> MakeBuildArguments(const BuildSettings& settings);     // arguments for hvigor
OwnedPointer<Tool> CreateProjectBuildTool();

}  // namespace HarmonyMcp
