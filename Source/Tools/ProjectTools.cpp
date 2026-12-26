#include "Tools/ProjectTools.h"

#include "Adapters/BuildTools.h"
#include "Adapters/ProjectModel.h"
#include "App/Configuration.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/WideString.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const infoSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one "
    "project root is configured.\"},"
    "\"product\":{\"type\":\"string\",\"description\":\"Product whose build results are listed. Default: default.\"}"
    "},\"additionalProperties\":false}";

const char* const dependenciesSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one "
    "project root is configured.\"},"
    "\"action\":{\"type\":\"string\",\"enum\":[\"list\",\"install\"],\"description\":\"Default list.\"},"
    "\"package\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":214,\"description\":\"Only for install: a package to add, for "
    "example @ohos/lottie or @ohos/lottie@2.0.0. Without it everything in oh-package.json5 is installed.\"},"
    "\"module\":{\"type\":\"string\",\"description\":\"Module whose oh-package.json5 is used. Default: the project itself.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Only for install: wait up to this many "
    "seconds. Default 45.\"}"
    "},\"additionalProperties\":false}";

const char* const cleanSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one "
    "project root is configured.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 45.\"}"
    "},\"additionalProperties\":false}";

const char* const lintSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one "
    "project root is configured.\"},"
    "\"path\":{\"type\":\"string\",\"description\":\"Absolute path of a file or directory inside of the project. Default: the "
    "whole project.\"},"
    "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":500,\"description\":\"Largest number of findings in the answer. "
    "Default 100.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 45.\"}"
    "},\"additionalProperties\":false}";

constexpr uint32_t ohpmListTimeoutMilliseconds = 60000;
constexpr uint32_t ohpmInstallTimeoutMilliseconds = 30 * 60 * 1000;
constexpr uint32_t hvigorCleanTimeoutMilliseconds = 10 * 60 * 1000;
constexpr uint32_t codeLinterTimeoutMilliseconds = 20 * 60 * 1000;
constexpr size_t lintReportLimitBytes = 64 * 1024 * 1024;
constexpr size_t findingLimit = 20;
constexpr int64_t defaultWaitSeconds = 45;
constexpr int64_t defaultLintLimit = 100;

bool DescribeProcessFailure(const ProcessResult& processResult, const char* programName, String& problem) {
    if (processResult.status == ProcessStatus::Completed && processResult.outputTruncated) {
        problem = String(programName) + " output was truncated. Cannot verify the result.";
        return true;
    }
    if (processResult.status == ProcessStatus::StartFailed) {
        problem = String(programName) + String(" could not be started: ") + DescribeSystemError(processResult.systemError);
        return true;
    }
    if (processResult.status == ProcessStatus::TimedOut) {
        problem = String(programName) + String(" did not end in time.");
        return true;
    }
    if (processResult.status == ProcessStatus::Cancelled) {
        problem = String("The operation was cancelled.");
        return true;
    }
    return false;
}

String OhpmReason(const ProcessResult& processResult) {
    const String reason = ParseOhpmError(processResult.output, processResult.errorOutput);
    if (!reason.IsEmpty()) {
        return reason;
    }
    return LimitText(StripTerminalCodes(processResult.errorOutput + processResult.output).Trim(), 4000);
}

// Letters, digits and the characters of package names and version ranges.
bool IsPackageNameValid(const String& packageName) {
    if (packageName.IsEmpty()) {
        return false;
    }
    for (size_t i = 0; i < packageName.Length(); ++i) {
        const char character = packageName[i];
        const bool isLetter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        const bool isDigit = character >= '0' && character <= '9';
        const bool isAllowed = isLetter || isDigit || character == '@' || character == '/' || character == '.' ||
            character == '_' || character == '-' || character == '^' || character == '~';
        if (!isAllowed) {
            return false;
        }
        if (i == 0 && !isLetter && !isDigit && character != '@') {
            return false;
        }
    }
    return true;
}

class ProjectInfoTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "project_info",
            "Project details",
            "Reads a HarmonyOS project: modules, products, signing, SDK versions and existing build results.",
            infoSchemaText);
        description.readOnly = true;
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        ProjectModel project;
        String problem;
        if (!OpenProject(arguments, *context.configuration, false, project, problem)) {
            return ToolResult::Failure(problem);
        }
        Array<BuildArtifact> artifacts;
        const String product = arguments.GetText("product");
        if (!FindBuildArtifacts(project, product, artifacts, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = ProjectToJson(project);
        const String bundle = ProductBundleName(project, product);
        if (!bundle.IsEmpty()) {
            data.SetText("effectiveBundleName", bundle);
        }
        data.Set("artifacts", ArtifactsToJson(artifacts, String()));
        return ToolResult::SuccessWithData(data);
    }
};

bool CheckDependencyDirectory(const Configuration& configuration, const String& root, const String& moduleName,
                              const String& directory, bool writable, String& problem) {
    ProjectModel project;
    if (!ReloadProject(configuration, root, writable, project, problem)) {
        return false;
    }
    const ProjectModule* module = moduleName.IsEmpty() ? nullptr : FindModule(project, moduleName);
    if ((!moduleName.IsEmpty() && !module) || !SamePath(module ? module->path : project.directory, directory) ||
        !DirectoryExists(directory)) {
        problem = String("The dependency directory is missing or has changed: ") + directory;
        return false;
    }
    if (writable) {
        return true;  // ReloadProject already checked the entire install scope.
    }
    const char* const files[] = {"oh-package.json5", "oh-package-lock.json5", "oh_modules"};
    for (const char* file : files) {
        const String expected = JoinPath(directory, file);
        String actual;
        if (!configuration.CheckReadPath(expected, actual, problem) || !SamePath(actual, expected) ||
            !IsPathInside(actual, project.directory)) {
            if (problem.IsEmpty()) {
                problem = String("A dependency path was redirected: ") + expected;
            }
            return false;
        }
    }
    return true;
}

class InstallDependenciesTask : public JobTask {
public:
    InstallDependenciesTask(const Configuration& toolConfiguration, const String& projectDirectory, const String& requestedModule,
                            const String& workingDirectory, const String& packageName)
        : configuration(toolConfiguration), root(projectDirectory), moduleName(requestedModule), directory(workingDirectory),
          dependency(packageName) {}

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText("directory", directory);
        progress.Report(String("Installing dependencies"));
        Array<String> nodeArguments;
        nodeArguments.Push(String("install"));
        if (dependency.IsEmpty()) {
            nodeArguments.Push(String("--all"));
        } else {
            nodeArguments.Push(dependency);
        }
        String problem;
        if (!CheckDependencyDirectory(configuration, root, moduleName, directory, true, problem)) {
            result.SetText("problem", problem);
            return false;
        }
        const ProcessResult processResult = RunNode(
            configuration, configuration.OhpmScriptPath(), nodeArguments, directory, &cancellation, ohpmInstallTimeoutMilliseconds);
        if (DescribeProcessFailure(processResult, "ohpm", problem)) {
            result.SetText("problem", problem);
            return false;
        }
        if (processResult.exitCode != 0) {
            const String reason = OhpmReason(processResult);
            result.SetText("problem", String("ohpm: ") + reason);
            return false;
        }
        result.SetBoolean("installed", true);
        return true;
    }

private:
    const Configuration& configuration;
    String root;
    String moduleName;
    String directory;
    String dependency;
};

class ProjectDependenciesTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "project_deps",
            "Project dependencies",
            "Lists or installs the ohpm dependencies of a project.",
            dependenciesSchemaText);
        description.openWorld = true;
        description.destructive = true;  // install can change the manifest and lockfile
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const bool install = arguments.GetText(String("action")) == String("install");
        ProjectModel project;
        String problem;
        if (!OpenProject(arguments, *context.configuration, install, project, problem)) {
            return ToolResult::Failure(problem);
        }
        if (!PrepareBuildEnvironment(*context.configuration, problem)) {
            return ToolResult::Failure(problem);
        }
        String directory = project.directory;
        const String moduleName = arguments.GetText(String("module"));
        if (!moduleName.IsEmpty()) {
            const ProjectModule* module = FindModule(project, moduleName);
            if (module == nullptr) {
                return ToolResult::Failure(String("The project has no module named ") + moduleName + String("."));
            }
            directory = module->path;
        }
        const String packageName = arguments.GetText(String("package"));
        if (!packageName.IsEmpty() && !IsPackageNameValid(packageName)) {
            return ToolResult::Failure(String("The package name is not valid."));
        }
        if (install) {
            const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), defaultWaitSeconds);
            const Configuration& configuration = *context.configuration;
            OwnedPointer<JobTask> task(new InstallDependenciesTask(configuration, project.directory, moduleName, directory, packageName));
            return StartJob(context, String("Install dependencies"), Move(task), waitSeconds, project.directory);
        }
        Array<String> nodeArguments;
        nodeArguments.Push(String("list"));
        if (!CheckDependencyDirectory(*context.configuration, project.directory, moduleName, directory, false, problem)) {
            return ToolResult::Failure(problem);
        }
        const ProcessResult processResult = RunNode(
            *context.configuration, context.configuration->OhpmScriptPath(), nodeArguments, directory, context.cancellation,
            ohpmListTimeoutMilliseconds, false);
        if (DescribeProcessFailure(processResult, "ohpm", problem)) {
            return ToolResult::Failure(problem);
        }
        if (processResult.exitCode != 0) {
            return ToolResult::Failure(String("ohpm: ") + OhpmReason(processResult));
        }
        const Array<InstalledDependency> dependencies = ParseDependencyList(processResult.output);
        JsonValue data = JsonValue::NewObject();
        data.SetText("directory", directory);
        JsonValue dependencyList = JsonValue::NewArray();
        for (size_t i = 0; i < dependencies.Count(); ++i) {
            JsonValue item = JsonValue::NewObject();
            item.SetText("name", dependencies[i].name);
            if (!dependencies[i].version.IsEmpty()) {
                item.SetText("version", dependencies[i].version);
            }
            dependencyList.Push(Move(item));
        }
        data.Set("dependencies", Move(dependencyList));
        return ToolResult::SuccessWithData(data);
    }
};

class CleanProjectTask : public JobTask {
public:
    CleanProjectTask(const Configuration& toolConfiguration, const String& projectDirectory)
        : configuration(toolConfiguration), directory(projectDirectory) {}

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)progress;
        result = JsonValue::NewObject();
        result.SetText("project", directory);
        Array<String> nodeArguments;
        nodeArguments.Push(String("clean"));
        nodeArguments.Push(String("--no-daemon"));
        String problem;
        ProjectModel project;
        if (!ReloadProject(configuration, directory, true, project, problem)) {
            result.SetText("problem", problem);
            return false;
        }
        const ProcessResult processResult = RunNode(
            configuration, configuration.HvigorScriptPath(), nodeArguments, directory, &cancellation, hvigorCleanTimeoutMilliseconds);
        if (DescribeProcessFailure(processResult, "hvigor", problem)) {
            result.SetText("problem", problem);
            return false;
        }
        const BuildReport report = ParseBuildOutput(processResult.output, processResult.errorOutput, processResult.exitCode == 0);
        result.SetBoolean("succeeded", report.succeeded);
        if (!report.succeeded) {
            result.Set("problems", ProblemsToJson(report.problems, findingLimit));
            return false;
        }
        return true;
    }

private:
    const Configuration& configuration;
    String directory;
};

class ProjectCleanTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "project_clean",
            "Clean a project",
            "Deletes the build results of a project with hvigor.",
            cleanSchemaText);
        description.destructive = true;
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        ProjectModel project;
        String problem;
        if (!OpenProject(arguments, *context.configuration, true, project, problem)) {
            return ToolResult::Failure(problem);
        }
        if (!PrepareBuildEnvironment(*context.configuration, problem)) {
            return ToolResult::Failure(problem);
        }
        const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), defaultWaitSeconds);
        const Configuration& configuration = *context.configuration;
        OwnedPointer<JobTask> task(new CleanProjectTask(configuration, project.directory));
        return StartJob(context, String("Clean project"), Move(task), waitSeconds, project.directory);
    }
};

bool PrepareLintFolder(const Configuration& configuration, const String& project, String& folder, String& problem) {
    String parent;
    if (!configuration.cacheRoot.IsEmpty()) {
        if (!configuration.PrepareCacheDirectory("lint", parent, problem)) {
            return false;
        }
    } else {
        const String expected = JoinPath(project, "build\\lint");
        uint32_t systemError = 0;
        if (!configuration.CheckWritePath(expected, parent, problem) || !SamePath(parent, expected) ||
            !CreateDirectories(parent, systemError) || !SamePath(ResolveRealPath(parent), expected)) {
            if (problem.IsEmpty()) {
                problem = String("Cannot create or verify the lint report directory: ") + expected;
            }
            return false;
        }
    }
    const String name = String::Format("run-%lu-%lu-%llu", GetCurrentProcessId(), GetCurrentThreadId(),
                                       static_cast<unsigned long long>(GetTickCount64()));
    folder = JoinPath(parent, name);
    const WideString native(ExtendedPath(folder));
    if (!SamePath(ResolveRealPath(parent), parent) || !CreateDirectoryW(native.Data(), nullptr)) {
        problem = String("Cannot reserve a new lint report directory: ") + folder;
        return false;
    }
    String checked;
    if (!configuration.CheckWritePath(folder, checked, problem) || !SamePath(checked, folder)) {
        problem = String("Cannot verify the new lint report directory: ") + folder;
        return false;
    }
    return true;
}

// Only touch the file in the directory just reserved for this invocation. This
// path is shared by completion, startup failure, cancellation and truncation.
bool FinishLintReport(const Configuration& configuration, const String& path, bool read, String& text, JsonValue& result) {
    String checked;
    String problem;
    if (!configuration.CheckWritePath(path, checked, problem) || !SamePath(checked, path)) {
        result.SetText("cleanupProblem", String("Cannot verify the lint report location: ") + path);
        return false;
    }
    uint32_t error = 0;
    const bool gotReport = read && ReadWholeFile(path, lintReportLimitBytes, text, error);
    const bool removed = RemoveFile(path, error) || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    if (!RemoveEmptyDirectory(ParentOf(path), error) || !removed) {
        result.SetText("cleanupProblem", String("Cannot fully remove the lint report directory: ") + ParentOf(path));
    }
    return gotReport;
}

class LintProjectTask : public JobTask {
public:
    LintProjectTask(const Configuration& toolConfiguration, const String& projectDirectory, const String& checkedPath, size_t findingsLimit)
        : configuration(toolConfiguration), directory(projectDirectory), checkedDirectory(checkedPath), limit(findingsLimit) {}

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)progress;
        result = JsonValue::NewObject();
        result.SetText("project", directory);
        result.SetText("path", checkedDirectory);
        String problem;
        ProjectModel project;
        String actual;
        String reportDirectory;
        if (!ReloadProject(configuration, directory, true, project, problem) ||
            !configuration.CheckReadPath(checkedDirectory, actual, problem) || !SamePath(checkedDirectory, actual) ||
            !IsPathInside(actual, directory) || (!FileExists(actual) && !DirectoryExists(actual)) ||
            !PrepareLintFolder(configuration, directory, reportDirectory, problem)) {
            if (problem.IsEmpty()) {
                problem = String("The checked path is missing or has changed: ") + checkedDirectory;
            }
            result.SetText("problem", problem);
            return false;
        }
        const String reportPath = JoinPath(reportDirectory, "report.json");

        Array<String> nodeArguments;
        nodeArguments.Push(String("-f"));
        nodeArguments.Push(String("json"));
        nodeArguments.Push(String("-o"));
        nodeArguments.Push(reportPath);
        nodeArguments.Push(checkedDirectory);
        const ProcessResult processResult = RunNode(
            configuration, configuration.CodeLinterScriptPath(), nodeArguments, directory, &cancellation, codeLinterTimeoutMilliseconds);
        const bool failed = DescribeProcessFailure(processResult, "codelinter", problem);
        String reportText;
        const bool reportRead = FinishLintReport(configuration, reportPath, !failed, reportText, result);
        if (failed) {
            result.SetText("problem", problem);
            return false;
        }

        // We do not pass --exit-on. A nonzero status is a tool failure even
        // when an empty or partial JSON report was written before it exited.
        if (processResult.exitCode != 0) {
            result.SetInteger("exitCode", processResult.exitCode);
            result.SetText("problem", String("The code linter failed with exit code ") +
                           String::FromInteger(processResult.exitCode) + ". " +
                           LimitText(StripTerminalCodes(processResult.errorOutput + processResult.output).Trim(), 4000));
            return false;
        }
        Array<BuildProblem> problems;
        if (!reportRead || !ParseLintReport(reportText, problems)) {
            const String detail = LimitText(StripTerminalCodes(processResult.errorOutput + processResult.output).Trim(), 4000);
            problem = String("The code linter gave no report: ") + detail;
            result.SetText("problem", problem);
            return false;
        }

        size_t errorCount = 0;
        size_t warningCount = 0;
        size_t suggestionCount = 0;
        for (size_t i = 0; i < problems.Count(); ++i) {
            if (problems[i].severity == String("error")) {
                ++errorCount;
            } else if (problems[i].severity == String("warning")) {
                ++warningCount;
            } else {
                ++suggestionCount;
            }
        }

        result.SetInteger("errorCount", static_cast<int64_t>(errorCount));
        result.SetInteger("warningCount", static_cast<int64_t>(warningCount));
        result.SetInteger("suggestionCount", static_cast<int64_t>(suggestionCount));
        result.Set("problems", ProblemsToJson(problems, limit));
        if (problems.Count() > limit) {
            result.SetBoolean("truncated", true);
        }
        return true;
    }

private:
    const Configuration& configuration;
    String directory;
    String checkedDirectory;
    size_t limit;
};

class ProjectLintTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "project_lint",
            "Check code",
            "Runs the code linter of DevEco Studio on a project and returns the findings.",
            lintSchemaText);
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        ProjectModel project;
        String problem;
        if (!OpenProject(arguments, *context.configuration, true, project, problem)) {
            return ToolResult::Failure(problem);
        }
        if (!PrepareBuildEnvironment(*context.configuration, problem)) {
            return ToolResult::Failure(problem);
        }
        const String requestedPath = arguments.GetText(String("path"));
        String checkedPath = project.directory;
        if (!requestedPath.IsEmpty()) {
            String resolvedPath;
            if (!context.configuration->CheckReadPath(requestedPath, resolvedPath, problem)) {
                return ToolResult::Failure(problem);
            }
            if (!IsPathInside(resolvedPath, project.directory) || (!FileExists(resolvedPath) && !DirectoryExists(resolvedPath))) {
                return ToolResult::Failure(String("The path does not exist inside of the project: ") + requestedPath);
            }
            checkedPath = resolvedPath;
        }
        const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), defaultWaitSeconds);
        const int64_t limit = arguments.GetInteger(String("limit"), defaultLintLimit);
        const size_t findingsLimit = limit > 0 ? static_cast<size_t>(limit) : static_cast<size_t>(defaultLintLimit);
        const Configuration& configuration = *context.configuration;
        OwnedPointer<JobTask> task(new LintProjectTask(configuration, project.directory, checkedPath, findingsLimit));
        return StartJob(context, String("Check code"), Move(task), waitSeconds, project.directory);
    }
};

}  // namespace

OwnedPointer<Tool> CreateProjectInfoTool() {
    return OwnedPointer<Tool>(new ProjectInfoTool());
}

OwnedPointer<Tool> CreateProjectDependenciesTool() {
    return OwnedPointer<Tool>(new ProjectDependenciesTool());
}

OwnedPointer<Tool> CreateProjectCleanTool() {
    return OwnedPointer<Tool>(new ProjectCleanTool());
}

OwnedPointer<Tool> CreateProjectLintTool() {
    return OwnedPointer<Tool>(new ProjectLintTool());
}

}  // namespace HarmonyMcp
