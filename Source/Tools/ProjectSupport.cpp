#include "Tools/ProjectSupport.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"

namespace HarmonyMcp {

namespace {

// ohpm --all and hvigor clean can touch every declared module. A module
// directory alone does not establish where its direct outputs will go.
bool CheckBuildPaths(const Configuration& configuration, const String& directory, String& problem) {
    const char* const names[] = {"build", "oh-package.json5", "oh-package-lock.json5", "oh_modules"};
    for (const char* name : names) {
        const String path = JoinPath(directory, name);
        String actual;
        if (!configuration.CheckWritePath(path, actual, problem) || !SamePath(actual, path)) {
            if (problem.IsEmpty()) {
                problem = String("A project path was redirected: ") + path;
            }
            return false;
        }
    }
    return true;
}

}  // namespace

bool OpenProject(const JsonValue& arguments, const Configuration& configuration, bool writable, ProjectModel& project, String& problem) {
    project = ProjectModel();
    problem.Clear();
    String path = arguments.GetText(String("project"));
    if (arguments.Find("project") == nullptr) {
        if (configuration.projectRoots.Count() == 1) {
            path = configuration.projectRoots[0];
        } else {
            problem = String("The parameter project is required: the absolute path of the project directory.");
            return false;
        }
    }
    if (path.Trim().IsEmpty()) {
        problem = "The project path must not be empty.";
        return false;
    }
    String resolvedPath;
    const bool allowed = writable ? configuration.CheckWritePath(path, resolvedPath, problem)
                                  : configuration.CheckReadPath(path, resolvedPath, problem);
    if (!allowed) {
        return false;
    }
    return ReloadProject(configuration, resolvedPath, writable, project, problem);
}

bool ReloadProject(const Configuration& configuration, const String& directory, bool writable, ProjectModel& project, String& problem) {
    String resolved;
    const bool allowed = writable ? configuration.CheckWritePath(directory, resolved, problem)
                                  : configuration.CheckReadPath(directory, resolved, problem);
    if (!allowed || !SamePath(directory, resolved)) {
        if (problem.IsEmpty()) {
            problem = String("The project directory was redirected: ") + directory;
        }
        return false;
    }
    if (!LoadProject(resolved, project, problem) || (writable && !CheckBuildPaths(configuration, project.directory, problem))) {
        return false;
    }
    for (const ProjectModule& module : project.modules) {
        String checked;
        const bool permitted = writable ? configuration.CheckWritePath(module.path, checked, problem)
                                        : configuration.CheckReadPath(module.path, checked, problem);
        if (!permitted || !SamePath(checked, module.path) || !IsPathInside(checked, project.directory)) {
            if (problem.IsEmpty()) {
                problem = String("The module directory was redirected: ") + module.path;
            }
            return false;
        }
        if (writable && !CheckBuildPaths(configuration, checked, problem)) {
            return false;
        }
    }
    return true;
}

bool PrepareBuildEnvironment(const Configuration& configuration, String& problem) {
    problem.Clear();
    if (configuration.devecoHome.IsEmpty() || !FileExists(configuration.NodePath())) {
        problem = String("DevEco Studio was not found or is not complete. Run env_doctor for details.");
        return false;
    }
    if (configuration.cacheRoot.IsEmpty()) {
        if (configuration.allowSystemDrive) {
            return true;
        }
        problem = String("cacheRoot is not set, so the build programs would write to the user directory on the system drive. Set cacheRoot in the configuration file.");
        return false;
    }
    const char* const directoryNames[] = {"home", "hvigor", "npm"};
    for (const char* name : directoryNames) {
        String path;
        if (!configuration.PrepareCacheDirectory(name, path, problem)) {
            return false;
        }
    }
    return true;
}

JsonValue ArtifactsToJson(const Array<BuildArtifact>& artifacts, const String& kind) {
    JsonValue array = JsonValue::NewArray();
    for (size_t i = 0; i < artifacts.Count(); ++i) {
        const BuildArtifact& artifact = artifacts[i];
        if (!kind.IsEmpty() && artifact.kind != kind) {
            continue;
        }
        JsonValue item = JsonValue::NewObject();
        item.SetText(String("path"), artifact.path);
        item.SetText(String("kind"), artifact.kind);
        if (!artifact.module.IsEmpty()) {
            item.SetText(String("module"), artifact.module);
            item.SetText("target", artifact.target);
        }
        item.SetBoolean(String("signed"), artifact.isSigned);
        item.SetInteger(String("byteCount"), static_cast<int64_t>(artifact.byteCount));
        array.Push(item);
    }
    return array;
}

}  // namespace HarmonyMcp
