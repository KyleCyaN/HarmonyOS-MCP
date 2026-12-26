#pragma once

#include "Adapters/BuildTools.h"
#include "Adapters/ProjectModel.h"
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

// Keep every selected file read-only to other processes and prevent its
// directory chain from being renamed until the last hdc send has completed.
class InstallSnapshot {
public:
    InstallSnapshot() = default;
    InstallSnapshot(const InstallSnapshot&) = delete;
    InstallSnapshot& operator=(const InstallSnapshot&) = delete;
    ~InstallSnapshot();
    bool Prepare(const Configuration& configuration, const String& projectDirectory,
                 const Array<BuildArtifact>& packages, String& problem);
    const Array<String>& Paths() const noexcept { return paths; }
private:
    void Release() noexcept;
    Array<void*> pins;
    Array<String> paths;
};

bool SameBuildScope(const ProjectModel& before, const ProjectModel& after, const String& product);

// Runs ohpm (when asked for) and hvigor. Returns true when the build succeeded.
// result has the members succeeded, kind, mode, product, duration, errorCount, warningCount, problems, artifacts and problem.
bool RunBuild(const Configuration& configuration, const BuildSettings& settings, const Event& cancellation, JobProgress& progress, JsonValue& result,
              Array<BuildArtifact>* packages = nullptr);
// Refuse ambiguous packages instead of relying on the order of directory entries.
bool SameBuildOutput(const BuildArtifact& first, const BuildArtifact& second);
bool SelectPackages(const Array<BuildArtifact>& candidates, Array<BuildArtifact>& packages, String& problem);
// Automatic installs must use the files selected by the build, still inside this project.
bool CheckInstallPackages(const Configuration& configuration, const String& projectDirectory,
                          const Array<BuildArtifact>& packages, Array<String>& paths, String& problem);
bool CheckInstallPath(const Configuration& configuration, const String& path, String& resolvedPath, String& problem);
bool CheckRequiredPackages(const ProjectModel& project, const String& product, const Array<BuildArtifact>& packages, String& problem);
Array<String> MakeBuildArguments(const BuildSettings& settings);     // arguments for hvigor
OwnedPointer<Tool> CreateProjectBuildTool();

}  // namespace HarmonyMcp
