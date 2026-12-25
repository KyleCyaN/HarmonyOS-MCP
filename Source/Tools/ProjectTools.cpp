#include "Tools/ProjectTools.h"

#include "Adapters/BuildTools.h"
#include "Adapters/ProjectModel.h"
#include "App/Configuration.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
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
        JsonValue data = ProjectToJson(project);
        data.Set(String("artifacts"), ArtifactsToJson(FindBuildArtifacts(project, arguments.GetText(String("product"))), String()));
        return ToolResult::SuccessWithData(data);
    }
};

class InstallDependenciesTask : public JobTask {
public:
    InstallDependenciesTask(const Configuration& toolConfiguration, const String& projectDirectory, const String& packageName)
        : configuration(toolConfiguration), directory(projectDirectory), dependency(packageName) {}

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
        const ProcessResult processResult = RunProcess(MakeNodeRequest(
            configuration, configuration.OhpmScriptPath(), nodeArguments, directory, &cancellation, ohpmInstallTimeoutMilliseconds));
        String problem;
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
            OwnedPointer<JobTask> task(new InstallDependenciesTask(configuration, directory, packageName));
            return StartJob(context, String("Install dependencies"), Move(task), waitSeconds);
        }
        Array<String> nodeArguments;
        nodeArguments.Push(String("list"));
        const ProcessResult processResult = RunProcess(MakeNodeRequest(
            *context.configuration, context.configuration->OhpmScriptPath(), nodeArguments, directory, context.cancellation,
            ohpmListTimeoutMilliseconds));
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
        const ProcessResult processResult = RunProcess(MakeNodeRequest(
            configuration, configuration.HvigorScriptPath(), nodeArguments, directory, &cancellation,
            hvigorCleanTimeoutMilliseconds));
        String problem;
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
        return StartJob(context, String("Clean project"), Move(task), waitSeconds);
    }
};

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
        const String reportDirectory = JoinPath(
            configuration.cacheRoot.IsEmpty() ? JoinPath(directory, String("build")) : configuration.cacheRoot, String("lint"));
        uint32_t directoryError = 0;
        if (!CreateDirectories(reportDirectory, directoryError)) {
            problem = String("The report directory could not be created: ") + DescribeSystemError(directoryError);
            result.SetText("problem", problem);
            return false;
        }
        const String reportPath = JoinPath(
            reportDirectory,
            String::Format(
                "report-%u-%llu.json",
                static_cast<unsigned int>(GetCurrentThreadId()),
                static_cast<unsigned long long>(GetTickCount64())));

        Array<String> nodeArguments;
        nodeArguments.Push(String("-f"));
        nodeArguments.Push(String("json"));
        nodeArguments.Push(String("-o"));
        nodeArguments.Push(reportPath);
        nodeArguments.Push(checkedDirectory);
        const ProcessResult processResult = RunProcess(MakeNodeRequest(
            configuration, configuration.CodeLinterScriptPath(), nodeArguments, directory, &cancellation,
            codeLinterTimeoutMilliseconds));
        if (DescribeProcessFailure(processResult, "codelinter", problem)) {
            result.SetText("problem", problem);
            return false;
        }

        String reportText;
        uint32_t readError = 0;
        const bool reportRead = ReadWholeFile(reportPath, lintReportLimitBytes, reportText, readError);
        uint32_t removeError = 0;
        (void)RemoveFile(reportPath, removeError);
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
        return StartJob(context, String("Check code"), Move(task), waitSeconds);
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
