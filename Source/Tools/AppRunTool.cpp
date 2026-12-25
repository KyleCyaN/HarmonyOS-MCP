#include "Tools/AppRunTool.h"

#include "Adapters/AppClient.h"
#include "Adapters/DeviceLog.h"
#include "Adapters/HdcClient.h"
#include "Adapters/ProjectModel.h"
#include "Adapters/UiInspector.h"
#include "App/Configuration.h"
#include "App/JobManager.h"
#include "Core/Base64.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Tools/ProjectBuildTool.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one project root is configured.\"},"
    "\"product\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Default: default.\"},"
    "\"mode\":{\"type\":\"string\",\"enum\":[\"debug\",\"release\"],\"description\":\"Default debug.\"},"
    "\"ability\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Ability to start. Default: the main ability.\"},"
    "\"skipBuild\":{\"type\":\"boolean\",\"description\":\"Install the files of the last build. Default false.\"},"
    "\"screenshot\":{\"type\":\"boolean\",\"description\":\"Return a picture of the app. Default true.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 50.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"additionalProperties\":false}";

struct RunSettings {
    BuildSettings build;
    bool skipBuild = false;
    String serial;
    String abilityName;
    String bundleName;
};

bool FailStep(JsonValue& result, const char* step, const String& problem) {
    result.SetText(String("step"), String(step));
    result.SetText(String("problem"), problem);
    return false;
}

// One file per kind and module: a signed file replaces an unsigned one.
void AddPackage(Array<BuildArtifact>& chosen, const BuildArtifact& artifact) {
    for (size_t i = 0; i < chosen.Count(); ++i) {
        if (chosen[i].kind != artifact.kind || chosen[i].module != artifact.module) {
            continue;
        }
        if (!chosen[i].isSigned && artifact.isSigned) {
            chosen[i] = artifact;
        }
        return;
    }
    chosen.Push(artifact);
}

bool HasCrashFile(const Array<CrashEntry>& crashes, const String& fileName) {
    for (size_t i = 0; i < crashes.Count(); ++i) {
        if (crashes[i].fileName == fileName) {
            return true;
        }
    }
    return false;
}

bool FindNewCrash(const DeviceLog& log, const String& bundleName, const Array<CrashEntry>& oldCrashes, CrashEntry& found) {
    Array<CrashEntry> crashes;
    String ignoredProblem;
    (void)log.ListCrashes(bundleName, crashes, ignoredProblem);
    for (size_t i = 0; i < crashes.Count(); ++i) {
        if (!HasCrashFile(oldCrashes, crashes[i].fileName)) {
            found = crashes[i];
            return true;
        }
    }
    return false;
}

JsonValue CrashToJson(const CrashReport& crash, const String& fileName, const String& kind) {
    JsonValue object = JsonValue::NewObject();
    object.SetText(String("file"), fileName);
    object.SetText(String("kind"), kind);
    object.SetText(String("reason"), crash.reason);
    if (!crash.message.IsEmpty()) {
        object.SetText(String("message"), crash.message);
    }
    if (!crash.stack.IsEmpty()) {
        object.Set(String("stack"), TextArrayToJson(crash.stack));
    }
    return object;
}

class RunTask : public JobTask {
public:
    RunTask(const Configuration& toolConfiguration, const RunSettings& settings)
        : configuration(toolConfiguration), runSettings(settings) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText(String("app"), runSettings.bundleName);
        result.SetText(String("device"), runSettings.serial);

        if (!runSettings.skipBuild) {
            JsonValue buildResult;
            const bool built = RunBuild(configuration, runSettings.build, cancellation, progress, buildResult);
            if (!built) {
                result.SetText(String("step"), String("build"));
                result.Set("build", Move(buildResult));
                return false;
            }
            JsonValue summary = JsonValue::NewObject();
            const String duration = buildResult.GetText(String("duration"));
            if (!duration.IsEmpty()) {
                summary.SetText(String("duration"), duration);
            }
            summary.SetInteger(String("warningCount"), buildResult.GetInteger(String("warningCount")));
            result.Set(String("build"), Move(summary));
        }

        ProjectModel project;
        String problem;
        (void)LoadProject(runSettings.build.projectDirectory, project, problem);
        const Array<BuildArtifact> found = FindBuildArtifacts(project, runSettings.build.productName);
        Array<BuildArtifact> packages;
        bool hasHap = false;
        for (size_t i = 0; i < found.Count(); ++i) {
            const BuildArtifact& artifact = found[i];
            if (artifact.kind != String("hap") && artifact.kind != String("hsp")) {
                continue;
            }
            if (FileNameOf(ParentOf(artifact.path)) == String("ohosTest")) {
                continue;
            }
            if (artifact.kind == String("hap")) {
                hasHap = true;
            }
            AddPackage(packages, artifact);
        }
        if (!hasHap) {
            return FailStep(result, "install", String("No HAP file was found. Build the project first."));
        }
        Array<String> paths;
        for (size_t i = 0; i < packages.Count(); ++i) {
            paths.Push(packages[i].path);
        }

        if (cancellation.IsSignaled()) {
            return FailStep(result, "install", String("The operation was cancelled."));
        }

        const HdcClient client(configuration, &cancellation);
        const AppClient apps(client, runSettings.serial);
        const DeviceLog log(client, runSettings.serial);

        progress.Report(String("Installing"));
        String ignoredProblem;
        (void)apps.Stop(runSettings.bundleName, ignoredProblem);
        if (!apps.Install(paths, problem)) {
            return FailStep(result, "install", problem);
        }
        result.Set(String("packages"), TextArrayToJson(paths));
        if (cancellation.IsSignaled()) {
            return FailStep(result, "install", String("The operation was cancelled."));
        }

        Array<CrashEntry> oldCrashes;
        (void)log.ListCrashes(runSettings.bundleName, oldCrashes, ignoredProblem);

        progress.Report(String("Starting"));
        LaunchRequest request;
        request.bundleName = runSettings.bundleName;
        request.abilityName = runSettings.abilityName;
        LaunchReport report;
        if (!apps.Launch(request, report, problem)) {
            return FailStep(result, "launch", problem);
        }
        result.SetText(String("ability"), report.abilityName);
        if (cancellation.IsSignaled()) {
            return FailStep(result, "launch", String("The operation was cancelled."));
        }

        (void)PauseFor(&cancellation, 2500);
        Array<int64_t> processIds;
        if (!apps.FindProcesses(runSettings.bundleName, processIds, problem)) {
            return FailStep(result, "check", problem);
        }
        if (cancellation.IsSignaled()) {
            return FailStep(result, "check", String("The operation was cancelled."));
        }

        CrashEntry newCrash;
        bool hasNewCrash = FindNewCrash(log, runSettings.bundleName, oldCrashes, newCrash);
        bool running = !processIds.IsEmpty();
        if (!hasNewCrash && !running) {
            // The process may still come up; look once more.
            (void)PauseFor(&cancellation, 2000);
            if (!apps.FindProcesses(runSettings.bundleName, processIds, problem)) {
                return FailStep(result, "check", problem);
            }
            hasNewCrash = FindNewCrash(log, runSettings.bundleName, oldCrashes, newCrash);
            running = !processIds.IsEmpty();
        }

        JsonValue processList = JsonValue::NewArray();
        for (size_t i = 0; i < processIds.Count(); ++i) {
            processList.Push(JsonValue::FromInteger(processIds[i]));
        }
        result.Set(String("processIds"), Move(processList));
        result.SetBoolean(String("running"), running);

        if (hasNewCrash || !running) {
            result.SetText(String("step"), String("check"));
            if (hasNewCrash) {
                CrashReport crash;
                String crashProblem;
                if (log.ReadCrash(newCrash.fileName, 3000, crash, crashProblem)) {
                    result.Set(String("crash"), CrashToJson(crash, newCrash.fileName, newCrash.kind));
                }
                result.SetText(String("problem"), String("The app crashed after its start."));
            } else {
                result.SetText(String("problem"), String("The app ended after its start. See log_read and crash_read."));
            }
            return false;
        }

        LogQuery query;
        for (size_t i = 0; i < processIds.Count(); ++i) {
            query.processIds.Push(processIds[i]);
        }
        query.minimumLevel = String("error");
        query.applicationOnly = true;
        query.sinceSeconds = 30;
        query.limit = 30;
        LogAnswer answer;
        if (log.Read(query, answer, problem) && !answer.lines.IsEmpty()) {
            result.Set(String("errorLines"), TextArrayToJson(answer.lines));
        }
        return true;
    }

private:
    const Configuration& configuration;
    RunSettings runSettings;
};

class AppRunTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "app_run",
            "Build and run an app",
            "Builds a project, installs it on a device, starts it and returns errors of the build or the app, or a picture of its "
            "first screen. Work that needs longer than waitSeconds returns a jobId.",
            inputSchemaText);
        description.readOnly = false;
        description.destructive = true;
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
        if (project.bundleName.IsEmpty()) {
            return ToolResult::Failure(String("The project has no bundle name in AppScope/app.json5."));
        }
        const String ability = arguments.GetText(String("ability"));
        if (!ability.IsEmpty() && !IsValidComponentName(ability)) {
            return ToolResult::Failure(String("The name of the ability is not valid: ") + ability);
        }
        const String product = arguments.GetText(String("product"));
        if (!product.IsEmpty() && !project.products.IsEmpty()) {
            bool found = false;
            for (size_t i = 0; i < project.products.Count(); ++i) {
                if (project.products[i].name == product) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                return ToolResult::Failure(String("The project has no product named ") + product + String("."));
            }
        }
        const bool skipBuild = arguments.GetBoolean(String("skipBuild"), false);
        if (!skipBuild && !PrepareBuildEnvironment(*context.configuration, problem)) {
            return ToolResult::Failure(problem);
        }

        const HdcClient client(*context.configuration, context.cancellation);
        String serial;
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }

        RunSettings settings;
        settings.skipBuild = skipBuild;
        settings.serial = serial;
        settings.abilityName = ability;
        settings.bundleName = project.bundleName;
        settings.build.projectDirectory = project.directory;
        settings.build.kind = String("hap");
        const String mode = arguments.GetText(String("mode"));
        if (!mode.IsEmpty()) {
            settings.build.mode = mode;
        }
        if (!product.IsEmpty()) {
            settings.build.productName = product;
        }
        settings.build.installDependencies = !DirectoryExists(JoinPath(project.directory, String("oh_modules")));

        const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), 50);
        ToolResult answer = StartJob(
            context,
            String("Run ") + project.bundleName,
            OwnedPointer<JobTask>(new RunTask(*context.configuration, settings)),
            waitSeconds);

        if (arguments.GetBoolean(String("screenshot"), true)) {
            const JsonValue json = answer.ToJson();
            const JsonValue* data = json.Find(String("structuredContent"));
            if (data != nullptr && data->GetText(String("state")) == String("succeeded")) {
                CaptureChoice choice;
                choice.bundleName = settings.bundleName;
                choice.image.longestSide = 1200;
                choice.image.quality = 85;
                ImageResult image;
                String captureProblem;
                if (UiInspector(client, serial).Capture(choice, image, captureProblem)) {
                    answer.AddImage(EncodeBase64(image.bytes), String(ImageMimeType(ImageFormat::Jpeg)));
                } else {
                    answer.AddText(String("No picture: ") + captureProblem);
                }
            }
        }
        return answer;
    }
};

}  // namespace

OwnedPointer<Tool> CreateAppRunTool() {
    return OwnedPointer<Tool>(new AppRunTool());
}

}  // namespace HarmonyMcp
