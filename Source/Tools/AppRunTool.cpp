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
    bool screenshot = true;
    String serial;
    LocalDeviceIdentity identity;
    ProjectModel project;
    String abilityName;
    String bundleName;
};

bool FailStep(JsonValue& result, const char* step, const String& problem) {
    result.SetText(String("step"), String(step));
    result.SetText(String("problem"), problem);
    return false;
}


bool HasCrashFile(const Array<CrashEntry>& crashes, const String& fileName) {
    for (size_t i = 0; i < crashes.Count(); ++i) {
        if (crashes[i].fileName == fileName) {
            return true;
        }
    }
    return false;
}

bool FindNewCrash(const DeviceLog& log, const String& bundleName, const Array<CrashEntry>& oldCrashes,
                  CrashEntry& found, JsonValue& result) {
    Array<CrashEntry> crashes;
    String problem;
    if (!log.ListCrashes(bundleName, crashes, problem)) {
        result.SetText("crashCheckProblem", problem);
        return false;
    }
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

        Array<BuildArtifact> packages;
        String problem;
        if (!runSettings.skipBuild) {
            JsonValue buildResult;
            const bool built = RunBuild(configuration, runSettings.build, cancellation, progress, buildResult, &packages);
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
        if (!ReloadProject(configuration, runSettings.build.projectDirectory, true, project, problem)) {
            return FailStep(result, "install", problem);
        }
        if (!SameBuildScope(runSettings.project, project, runSettings.build.productName)) {
            return FailStep(result, "install", "The project modules or product bundle name changed before installation.");
        }
        if (runSettings.skipBuild) {
            Array<BuildArtifact> found;
            if (!FindBuildArtifacts(project, runSettings.build.productName, found, problem)) {
                return FailStep(result, "install", problem);
            }
            Array<BuildArtifact> existing;
            for (const auto& file : found) {
                if (file.target != "ohosTest") {
                    existing.Push(file);
                }
            }
            if (!SelectPackages(existing, packages, problem) ||
                !CheckRequiredPackages(project, runSettings.build.productName, packages, problem)) {
                return FailStep(result, "install", problem);
            }
        }
        Array<String> paths;
        if (!CheckInstallPackages(configuration, runSettings.build.projectDirectory, packages, paths, problem)) {
            return FailStep(result, "install", problem);
        }

        if (cancellation.IsSignaled()) {
            return FailStep(result, "install", String("The operation was cancelled."));
        }

        const HdcClient client(configuration, &cancellation, &runSettings.identity);
        const AppClient apps(client, runSettings.serial, &runSettings.identity);
        const DeviceLog log(client, runSettings.serial);

        progress.Report(String("Installing"));
        if (!runSettings.identity.Verify(problem)) {
            return FailStep(result, "install", problem);
        }
        String ignoredProblem;
        (void)apps.Stop(runSettings.bundleName, ignoredProblem);
        {
            if (!ReloadProject(configuration, runSettings.build.projectDirectory, true, project, problem)) {
                return FailStep(result, "install", problem);
            }
            if (!SameBuildScope(runSettings.project, project, runSettings.build.productName)) {
                return FailStep(result, "install", "The project changed while stopping the previous app.");
            }
            InstallSnapshot snapshot;
            if (!snapshot.Prepare(configuration, runSettings.build.projectDirectory, packages, problem) ||
                !apps.Install(snapshot.Paths(), problem) || !runSettings.identity.Verify(problem)) {
                return FailStep(result, "install", problem);
            }
        }
        result.Set(String("packages"), TextArrayToJson(paths));
        if (cancellation.IsSignaled()) {
            return FailStep(result, "install", String("The operation was cancelled."));
        }

        Array<CrashEntry> oldCrashes;
        String baselineProblem;
        const bool haveCrashBaseline = log.ListCrashes(runSettings.bundleName, oldCrashes, baselineProblem);
        if (!haveCrashBaseline) {
            // Previously existing reports could otherwise be attributed to this launch.
            result.SetText("crashCheckProblem", baselineProblem);
        }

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
        bool hasNewCrash = haveCrashBaseline && FindNewCrash(log, runSettings.bundleName, oldCrashes, newCrash, result);
        bool running = !processIds.IsEmpty();
        if (!hasNewCrash && !running) {
            // The process may still come up; look once more.
            (void)PauseFor(&cancellation, 2000);
            if (!apps.FindProcesses(runSettings.bundleName, processIds, problem)) {
                return FailStep(result, "check", problem);
            }
            hasNewCrash = haveCrashBaseline && FindNewCrash(log, runSettings.bundleName, oldCrashes, newCrash, result);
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
        if (runSettings.screenshot && !cancellation.IsSignaled()) {
            if (!runSettings.identity.Verify(problem)) {
                return FailStep(result, "check", problem);
            }
            progress.Report("Capturing the first screen");
            CaptureChoice choice;
            choice.bundleName = runSettings.bundleName;
            choice.image.longestSide = 1200;
            choice.image.quality = 85;
            ImageResult image;
            if (UiInspector(client, runSettings.serial).Capture(choice, image, problem)) {
                if (!runSettings.identity.Verify(problem)) {
                    return FailStep(result, "check", problem);
                }
                progress.SetJpeg(EncodeBase64(image.bytes));
                result.SetBoolean("screenshotCaptured", true);
            } else {
                result.SetBoolean("screenshotCaptured", false);
                result.SetText("screenshotProblem", problem);
            }
        }
        if (!runSettings.identity.Verify(problem)) {
            return FailStep(result, "check", problem);
        }
        return !cancellation.IsSignaled();
    }

private:
    const Configuration& configuration;
    RunSettings runSettings;
};

class AppRunTool : public Tool {
public:
    explicit AppRunTool(PortOwnerFunction lookup) : findOwner(lookup) {}
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "app_run",
            "Build and run an app",
            "Builds a project, installs it on a device, starts it and returns errors of the build or the app, or a picture of its "
            "first screen. Work that needs longer than waitSeconds returns a jobId.",
            inputSchemaText);
        description.readOnly = false;
        description.destructive = true;
        description.idempotent = false;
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
        const String bundle = ProductBundleName(project, product);
        if (!IsValidBundleName(bundle)) {
            return ToolResult::Failure("The selected product has no valid bundle name.");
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
        if (!settings.identity.Capture(serial, problem, findOwner)) {
            return ToolResult::Failure(problem);
        }
        settings.skipBuild = skipBuild;
        settings.screenshot = arguments.GetBoolean("screenshot", true);
        settings.serial = serial;
        settings.abilityName = ability;
        settings.bundleName = bundle;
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
        settings.project = project;
        return StartJob(context, String("Run ") + bundle,
                        OwnedPointer<JobTask>(new RunTask(*context.configuration, settings)),
                        waitSeconds, project.directory, serial);
    }
private:
    PortOwnerFunction findOwner;
};

}  // namespace

OwnedPointer<Tool> CreateAppRunTool(PortOwnerFunction lookup) {
    return OwnedPointer<Tool>(new AppRunTool(lookup));
}

}  // namespace HarmonyMcp
