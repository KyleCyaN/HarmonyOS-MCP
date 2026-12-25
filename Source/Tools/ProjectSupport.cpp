#include "Tools/ProjectSupport.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"

namespace HarmonyMcp {

bool OpenProject(const JsonValue& arguments, const Configuration& configuration, bool writable, ProjectModel& project, String& problem) {
    project = ProjectModel();
    problem.Clear();
    String path = arguments.GetText(String("project"));
    if (path.IsEmpty()) {
        if (configuration.projectRoots.Count() == 1) {
            path = configuration.projectRoots[0];
        } else {
            problem = String("The parameter project is required: the absolute path of the project directory.");
            return false;
        }
    }
    String resolvedPath;
    const bool allowed = writable ? configuration.CheckWritePath(path, resolvedPath, problem)
                                  : configuration.CheckReadPath(path, resolvedPath, problem);
    if (!allowed) {
        return false;
    }
    return LoadProject(resolvedPath, project, problem);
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
        const String path = JoinPath(configuration.cacheRoot, String(name));
        uint32_t systemError = 0;
        if (!CreateDirectories(path, systemError)) {
            problem = String("The directory ") + path + " could not be created: " + DescribeSystemError(systemError);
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
        }
        item.SetBoolean(String("signed"), artifact.isSigned);
        item.SetInteger(String("byteCount"), static_cast<int64_t>(artifact.byteCount));
        array.Push(item);
    }
    return array;
}

}  // namespace HarmonyMcp
