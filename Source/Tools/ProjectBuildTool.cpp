#include "Tools/ProjectBuildTool.h"

#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const size_t logByteLimit = 4000;

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one project root is configured.\"},"
    "\"kind\":{\"type\":\"string\",\"enum\":[\"hap\",\"hsp\",\"har\",\"app\"],\"description\":\"hap: installable module, app: package for the store. Default hap.\"},"
    "\"module\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Module to build. Default: every module that fits the kind. Not used for app.\"},"
    "\"target\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Target of the module. Default: default.\"},"
    "\"product\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Default: default.\"},"
    "\"mode\":{\"type\":\"string\",\"enum\":[\"debug\",\"release\"],\"description\":\"Default: debug, for app release.\"},"
    "\"installDependencies\":{\"type\":\"boolean\",\"description\":\"Run ohpm install first. Default: only when the directory oh_modules is missing.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 45.\"},"
    "\"problemLimit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":500,\"description\":\"Largest number of errors and warnings in the answer. Default 50.\"}"
    "},\"additionalProperties\":false}";

String ProcessProblem(const ProcessResult& processResult, const char* programName) {
    if (processResult.status == ProcessStatus::Completed) {
        return String();
    }
    if (processResult.status == ProcessStatus::StartFailed) {
        return String(programName) + " could not be started: " + DescribeSystemError(processResult.systemError);
    }
    if (processResult.status == ProcessStatus::TimedOut) {
        return String(programName) + " did not end in time.";
    }
    return String("The operation was cancelled.");
}

// Last part of the text, starting at a character boundary.
String TailText(const String& text) {
    if (text.Length() <= logByteLimit) {
        return text;
    }
    size_t start = text.Length() - logByteLimit;
    while (start < text.Length() && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
        ++start;
    }
    return text.Substring(start);
}

String BuildTaskName(const String& kind) {
    if (kind == String("hsp")) {
        return String("assembleHsp");
    }
    if (kind == String("har")) {
        return String("assembleHar");
    }
    if (kind == String("app")) {
        return String("assembleApp");
    }
    return String("assembleHap");
}

bool ContainsText(const Array<String>& texts, const String& wanted) {
    for (size_t i = 0; i < texts.Count(); ++i) {
        if (texts[i] == wanted) {
            return true;
        }
    }
    return false;
}

class BuildTask : public JobTask {
public:
    BuildTask(const Configuration& toolConfiguration, const BuildSettings& buildSettings)
        : configuration(toolConfiguration), settings(buildSettings) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        return RunBuild(configuration, settings, cancellation, progress, result);
    }

private:
    const Configuration& configuration;
    BuildSettings settings;
};

class ProjectBuildTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "project_build",
            "Build a project",
            "Builds a HarmonyOS project with hvigor and returns structured errors with file and line, or the built files. Builds that need longer than waitSeconds return a jobId.",
            inputSchemaText);
        description.readOnly = false;
        description.destructive = false;
        description.idempotent = true;
        description.openWorld = true;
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

        String kind = arguments.GetText(String("kind"));
        if (kind.IsEmpty()) {
            kind = String("hap");
        }
        String moduleName = arguments.GetText(String("module"));
        String targetName = arguments.GetText(String("target"));
        String productName = arguments.GetText(String("product"));
        String mode = arguments.GetText(String("mode"));

        if (moduleName.IsEmpty() && !targetName.IsEmpty()) {
            return ToolResult::Failure(String("The parameter target needs the parameter module."));
        }
        if (!moduleName.IsEmpty()) {
            const ProjectModule* module = FindModule(project, moduleName);
            if (module == nullptr) {
                return ToolResult::Failure(String("The project has no module named ") + moduleName + String("."));
            }
            if (!targetName.IsEmpty() && !module->targets.IsEmpty() && !ContainsText(module->targets, targetName)) {
                return ToolResult::Failure(String("The module ") + moduleName + String(" has no target named ") + targetName + String("."));
            }
        }
        if (!productName.IsEmpty() && !project.products.IsEmpty()) {
            bool found = false;
            for (size_t i = 0; i < project.products.Count(); ++i) {
                if (project.products[i].name == productName) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                return ToolResult::Failure(String("The project has no product named ") + productName + String("."));
            }
        }

        BuildSettings settings;
        settings.projectDirectory = project.directory;
        settings.kind = kind;
        settings.moduleName = moduleName;
        if (!targetName.IsEmpty()) {
            settings.targetName = targetName;
        }
        if (!productName.IsEmpty()) {
            settings.productName = productName;
        }
        if (!mode.IsEmpty()) {
            settings.mode = mode;
        } else if (kind == String("app")) {
            settings.mode = String("release");
        } else {
            settings.mode = String("debug");
        }
        const JsonValue* installMember = arguments.Find(String("installDependencies"));
        if (installMember != nullptr) {
            settings.installDependencies = installMember->AsBoolean(false);
        } else {
            settings.installDependencies = !DirectoryExists(JoinPath(project.directory, String("oh_modules")));
        }
        settings.problemLimit = static_cast<size_t>(arguments.GetInteger(String("problemLimit"), 50));

        const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), 45);
        const String title = String("Build ") + kind + String(" (") + settings.mode + String(")");
        return StartJob(context, title, OwnedPointer<JobTask>(new BuildTask(*context.configuration, settings)), waitSeconds);
    }
};

}  // namespace

Array<String> MakeBuildArguments(const BuildSettings& settings) {
    Array<String> arguments;
    arguments.Push(BuildTaskName(settings.kind));
    arguments.Push(String("--mode"));
    arguments.Push(settings.kind == String("app") ? String("project") : String("module"));
    arguments.Push(String("-p"));
    arguments.Push(String("product=") + settings.productName);
    if (settings.kind != String("app") && !settings.moduleName.IsEmpty()) {
        arguments.Push(String("-p"));
        arguments.Push(String("module=") + settings.moduleName + String("@") + settings.targetName);
    }
    arguments.Push(String("-p"));
    arguments.Push(String("buildMode=") + settings.mode);
    arguments.Push(String("--no-daemon"));
    return arguments;
}

bool RunBuild(const Configuration& configuration, const BuildSettings& settings, const Event& cancellation, JobProgress& progress, JsonValue& result) {
    result = JsonValue::NewObject();
    result.SetBoolean(String("succeeded"), false);
    result.SetText(String("kind"), settings.kind);
    result.SetText(String("mode"), settings.mode);
    result.SetText(String("product"), settings.productName);

    if (settings.installDependencies) {
        progress.Report(String("Installing dependencies"));
        Array<String> installArguments;
        installArguments.Push(String("install"));
        installArguments.Push(String("--all"));
        const ProcessResult installResult = RunProcess(MakeNodeRequest(
            configuration, configuration.OhpmScriptPath(), installArguments, settings.projectDirectory, &cancellation, 30 * 60 * 1000));
        const String installProblem = ProcessProblem(installResult, "ohpm");
        if (!installProblem.IsEmpty()) {
            result.SetText(String("problem"), installProblem);
            return false;
        }
        if (installResult.exitCode != 0) {
            String reason = ParseOhpmError(installResult.output, installResult.errorOutput);
            if (reason.IsEmpty()) {
                reason = LimitText(StripTerminalCodes(installResult.errorOutput + installResult.output).Trim(), 4000);
            }
            result.SetText(String("problem"), String("The dependencies could not be installed: ") + reason);
            return false;
        }
    }

    progress.Report(String("Building"));
    const Array<String> buildArguments = MakeBuildArguments(settings);
    const ProcessResult buildResult = RunProcess(MakeNodeRequest(
        configuration, configuration.HvigorScriptPath(), buildArguments, settings.projectDirectory, &cancellation, 60 * 60 * 1000));
    const String buildProblem = ProcessProblem(buildResult, "hvigor");
    if (!buildProblem.IsEmpty()) {
        result.SetText(String("problem"), buildProblem);
        return false;
    }

    const BuildReport report = ParseBuildOutput(buildResult.output, buildResult.errorOutput, buildResult.exitCode == 0);
    result.SetBoolean(String("succeeded"), report.succeeded);
    if (!report.duration.IsEmpty()) {
        result.SetText(String("duration"), report.duration);
    }
    result.SetInteger(String("errorCount"), static_cast<int64_t>(report.errorCount));
    result.SetInteger(String("warningCount"), static_cast<int64_t>(report.warningCount));
    result.Set(String("problems"), ProblemsToJson(report.problems, settings.problemLimit));
    if (report.problems.Count() > settings.problemLimit) {
        result.SetBoolean(String("truncated"), true);
    }

    if (!report.succeeded) {
        if (report.problems.Count() == 1 && report.problems[0].file.IsEmpty()) {
            const String combined = StripTerminalCodes(buildResult.errorOutput + String("\n") + buildResult.output).Trim();
            result.SetText(String("log"), TailText(combined));
        }
        return false;
    }

    ProjectModel project;
    String problem;
    if (LoadProject(settings.projectDirectory, project, problem)) {
        result.Set(String("artifacts"), ArtifactsToJson(FindBuildArtifacts(project, settings.productName), settings.kind));
    }
    const JsonValue* artifacts = result.Find(String("artifacts"));
    if (artifacts == nullptr || artifacts->Count() == 0) {
        result.SetText(String("hint"), String("The build succeeded but no file was found at the usual place. See project_info."));
    }
    return true;
}

OwnedPointer<Tool> CreateProjectBuildTool() {
    return OwnedPointer<Tool>(new ProjectBuildTool());
}

}  // namespace HarmonyMcp
