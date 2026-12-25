#include "Tools/TestRunTool.h"

#include "Adapters/AppClient.h"
#include "Adapters/BuildTools.h"
#include "Adapters/HdcClient.h"
#include "Adapters/ProjectModel.h"
#include "Adapters/TestReport.h"
#include "App/Configuration.h"
#include "App/JobManager.h"
#include "Core/FileSystem.h"
#include "Core/Json5.h"
#include "Core/Process.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Core/Thread.h"
#include "Tools/ProjectBuildTool.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const size_t maximumTestModuleFileBytes = 1048576;
const size_t maximumLocalReportBytes = 16777216;
const size_t maximumCaseNameBytes = 200;
const uint32_t testRunExtraMilliseconds = 1800000;
const uint32_t testInstallTimeoutMilliseconds = 30 * 60 * 1000;
const char* const ohosTestDirectory = "src\\ohosTest";
const char* const localTestDirectory = "src\\test";
const char* const screenLockedCode = "10106102";
const char* const unlockCommandPrefix = "uitest uiInput dircFling 2; sleep 2; ";

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one project root is configured.\"},"
    "\"where\":{\"type\":\"string\",\"enum\":[\"local\",\"device\"],\"description\":\"Default local.\"},"
    "\"module\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Default: the only module that has such tests.\"},"
    "\"product\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Default: default.\"},"
    "\"cases\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":50,\"items\":{\"type\":\"string\"},\"description\":\"Suites or single cases, for example [\\\"LoginSuite\\\", \\\"CartSuite#adds\\\"]. Default: all.\"},"
    "\"includePassed\":{\"type\":\"boolean\",\"description\":\"List the passed cases too. Default false.\"},"
    "\"caseTimeoutSeconds\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":600,\"description\":\"Limit for one case on a device. Default 15.\"},"
    "\"timeoutSeconds\":{\"type\":\"integer\",\"minimum\":10,\"maximum\":3600,\"description\":\"Limit for the whole run after the build. Default 600.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 50.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"additionalProperties\":false}";

struct TestRunSettings {
    ProjectModel project;
    String moduleName;
    String modulePath;
    String moduleType;
    String productName = "default";
    String scope;
    bool onDevice = false;
    String testModuleName;
    String serial;
    bool includePassed = false;
    int64_t caseTimeoutSeconds = 15;
    int64_t timeoutSeconds = 600;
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

bool IsCaseCharacter(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
        (character >= '0' && character <= '9') || character == '_' || character == '-' || character == '.' ||
        character == '$';
}

bool IsValidCaseName(const String& name) {
    const size_t length = name.Length();
    if (length == 0 || length > maximumCaseNameBytes) {
        return false;
    }
    bool hasHash = false;
    for (size_t i = 0; i < length; ++i) {
        const char character = name[i];
        if (character == '#') {
            if (hasHash || i == 0 || i + 1 == length) {
                return false;
            }
            hasHash = true;
            continue;
        }
        if (!IsCaseCharacter(character)) {
            return false;
        }
    }
    return true;
}

bool HasProduct(const ProjectModel& project, const String& productName) {
    for (size_t i = 0; i < project.products.Count(); ++i) {
        if (project.products[i].name == productName) {
            return true;
        }
    }
    return false;
}

String JoinNames(const Array<String>& names) {
    String joined;
    for (size_t i = 0; i < names.Count(); ++i) {
        if (i > 0) {
            joined.Append(String(", "));
        }
        joined.Append(names[i]);
    }
    return joined;
}

// Reads the name of the test module from src\ohosTest\module.json5. Empty when there is none.
String ReadTestModuleName(const String& modulePath) {
    const String path = JoinPath(JoinPath(modulePath, String(ohosTestDirectory)), String("module.json5"));
    String content;
    uint32_t systemError = 0;
    if (!ReadWholeFile(path, maximumTestModuleFileBytes, content, systemError)) {
        return String();
    }
    JsonValue root;
    JsonParseError error;
    if (!ParseJson5(content, root, error) || !root.IsObject()) {
        return String();
    }
    const JsonValue* moduleMember = root.Find(String("module"));
    if (moduleMember == nullptr || !moduleMember->IsObject()) {
        return String();
    }
    const JsonValue* nameMember = moduleMember->Find(String("name"));
    if (nameMember == nullptr || !nameMember->IsText()) {
        return String();
    }
    const String name = nameMember->AsText();
    return IsValidComponentName(name) ? name : String();
}

void CopyReportMembers(const JsonValue& reportJson, JsonValue& result) {
    for (size_t i = 0; i < reportJson.Count(); ++i) {
        result.Set(reportJson.MemberAt(i).name, reportJson.MemberAt(i).value);
    }
}

bool InstallDependencies(const Configuration& configuration, const String& projectDirectory, const Event& cancellation,
                         JobProgress& progress, JsonValue& result) {
    progress.Report(String("Installing dependencies"));
    Array<String> installArguments;
    installArguments.Push(String("install"));
    installArguments.Push(String("--all"));
    const ProcessResult installResult = RunProcess(MakeNodeRequest(
        configuration, configuration.OhpmScriptPath(), installArguments, projectDirectory, &cancellation,
        testInstallTimeoutMilliseconds));
    if (installResult.status == ProcessStatus::StartFailed) {
        result.SetText(String("problem"), String("ohpm could not be started: ") + DescribeSystemError(installResult.systemError));
        return false;
    }
    if (installResult.status == ProcessStatus::TimedOut) {
        result.SetText(String("problem"), String("ohpm did not end in time."));
        return false;
    }
    if (installResult.status == ProcessStatus::Cancelled) {
        result.SetText(String("problem"), String("The operation was cancelled."));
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
    return true;
}

bool AnswerReport(const TestReport& report, bool includePassed, bool onDevice, const String& scope, JsonValue& result) {
    const JsonValue reportJson = TestReportToJson(report, includePassed);
    CopyReportMembers(reportJson, result);
    if (!report.problem.IsEmpty()) {
        return FailStep(result, "run", report.problem);
    }
    if (!report.finished) {
        const String notFinished = onDevice
            ? String("The test program ended before all cases were done. See crash_read.")
            : String("The test program ended before all cases were done.");
        return FailStep(result, "run", notFinished);
    }
    if (report.cases.IsEmpty()) {
        if (!scope.IsEmpty()) {
            return FailStep(result, "run", String("No case ran. Check the names in cases."));
        }
        return FailStep(result, "run", String("The module has no test cases."));
    }
    if (report.failedCount > 0) {
        return FailStep(result, "test",
                        String::Format("%lld of %zu cases failed.",
                                       static_cast<long long>(report.failedCount),
                                       static_cast<size_t>(report.cases.Count())));
    }
    return true;
}

// The target ohosTest is usually not listed in the build-profile.json5 of the project.
void AddTestTarget(ProjectModel& project, const String& moduleName) {
    for (size_t i = 0; i < project.modules.Count(); ++i) {
        ProjectModule& projectModule = project.modules[i];
        if (projectModule.name != moduleName) {
            continue;
        }
        if (projectModule.targets.IsEmpty()) {
            projectModule.targets.Push(String("default"));
        }
        for (size_t j = 0; j < projectModule.targets.Count(); ++j) {
            if (projectModule.targets[j] == String("ohosTest")) {
                return;
            }
        }
        projectModule.targets.Push(String("ohosTest"));
        return;
    }
}

class TestRunTask : public JobTask {
public:
    TestRunTask(const Configuration& toolConfiguration, const TestRunSettings& settings)
        : configuration(toolConfiguration), testSettings(settings) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText(String("module"), testSettings.moduleName);
        result.SetText(String("where"), testSettings.onDevice ? String("device") : String("local"));
        if (testSettings.onDevice) {
            return RunOnDevice(cancellation, progress, result);
        }
        return RunLocally(cancellation, progress, result);
    }

private:
    bool RunLocally(const Event& cancellation, JobProgress& progress, JsonValue& result) {
        if (!DirectoryExists(JoinPath(testSettings.project.directory, String("oh_modules")))) {
            if (!InstallDependencies(configuration, testSettings.project.directory, cancellation, progress, result)) {
                result.SetText(String("step"), String("install"));
                return false;
            }
            if (cancellation.IsSignaled()) {
                return FailStep(result, "run", String("The operation was cancelled."));
            }
        }

        const String resultFile = JoinPath(JoinPath(testSettings.modulePath, String(".test\\") + testSettings.productName),
                                           String("intermediates\\test\\coverage_data\\test_result.txt"));
        if (FileExists(resultFile)) {
            uint32_t removeError = 0;
            (void)RemoveFile(resultFile, removeError);
        }

        progress.Report(String("Building and running"));
        Array<String> runArguments;
        runArguments.Push(String("test"));
        runArguments.Push(String("-p"));
        runArguments.Push(String("module=") + testSettings.moduleName);
        runArguments.Push(String("-p"));
        runArguments.Push(String("product=") + testSettings.productName);
        runArguments.Push(String("-p"));
        runArguments.Push(String("coverage=false"));
        if (!testSettings.scope.IsEmpty()) {
            runArguments.Push(String("-p"));
            runArguments.Push(String("scope=") + testSettings.scope);
        }
        runArguments.Push(String("--no-daemon"));
        const uint32_t timeoutMilliseconds =
            static_cast<uint32_t>(testSettings.timeoutSeconds * 1000 + testRunExtraMilliseconds);
        const ProcessResult runResult = RunProcess(MakeNodeRequest(
            configuration, configuration.HvigorScriptPath(), runArguments, testSettings.project.directory, &cancellation,
            timeoutMilliseconds));
        if (runResult.status != ProcessStatus::Completed) {
            if (runResult.status == ProcessStatus::Cancelled) {
                return FailStep(result, "run", String("The operation was cancelled."));
            }
            if (runResult.status == ProcessStatus::TimedOut) {
                return FailStep(result, "run", String("The tests did not end in time."));
            }
            return FailStep(result, "run", String("hvigor could not be started: ") + DescribeSystemError(runResult.systemError));
        }

        if (FileExists(resultFile)) {
            String reportText;
            uint32_t readError = 0;
            (void)ReadWholeFile(resultFile, maximumLocalReportBytes, reportText, readError);
            const TestReport report = ParseLocalTestReport(reportText);
            return AnswerReport(report, testSettings.includePassed, false, testSettings.scope, result);
        }

        const BuildReport buildReport = ParseBuildOutput(runResult.output, runResult.errorOutput, runResult.exitCode == 0);
        result.Set(String("problems"), ProblemsToJson(buildReport.problems, 50));
        if (!buildReport.succeeded) {
            return FailStep(result, "build", String("The tests could not be built."));
        }
        return FailStep(result, "run", String("hvigor wrote no test result."));
    }

    bool RunOnDevice(const Event& cancellation, JobProgress& progress, JsonValue& result) {
        const bool installDependencies =
            !DirectoryExists(JoinPath(testSettings.project.directory, String("oh_modules")));

        if (testSettings.moduleType != String("har")) {
            BuildSettings packageBuild;
            packageBuild.projectDirectory = testSettings.project.directory;
            packageBuild.kind = String("hap");
            packageBuild.productName = testSettings.productName;
            packageBuild.mode = String("debug");
            packageBuild.installDependencies = installDependencies;
            JsonValue buildResult;
            if (!RunBuild(configuration, packageBuild, cancellation, progress, buildResult)) {
                result.SetText(String("step"), String("build"));
                result.Set(String("build"), Move(buildResult));
                return false;
            }
        }

        BuildSettings testBuild;
        testBuild.projectDirectory = testSettings.project.directory;
        testBuild.kind = String("hap");
        testBuild.moduleName = testSettings.moduleName;
        testBuild.targetName = String("ohosTest");
        testBuild.productName = testSettings.productName;
        testBuild.mode = String("debug");
        testBuild.installDependencies = installDependencies && testSettings.moduleType == String("har");
        JsonValue testBuildResult;
        if (!RunBuild(configuration, testBuild, cancellation, progress, testBuildResult)) {
            result.SetText(String("step"), String("build"));
            result.Set(String("build"), Move(testBuildResult));
            return false;
        }

        ProjectModel loaded;
        String problem;
        (void)LoadProject(testSettings.project.directory, loaded, problem);
        AddTestTarget(loaded, testSettings.moduleName);
        const Array<BuildArtifact> found = FindBuildArtifacts(loaded, testSettings.productName);
        Array<BuildArtifact> packages;
        if (testSettings.moduleType != String("har")) {
            for (size_t i = 0; i < found.Count(); ++i) {
                const BuildArtifact& artifact = found[i];
                if (artifact.kind != String("hap") && artifact.kind != String("hsp")) {
                    continue;
                }
                if (FileNameOf(ParentOf(artifact.path)) == String("ohosTest")) {
                    continue;
                }
                AddPackage(packages, artifact);
            }
        }
        Array<BuildArtifact> testPackages;
        for (size_t i = 0; i < found.Count(); ++i) {
            const BuildArtifact& artifact = found[i];
            if (artifact.kind != String("hap") || artifact.module != testSettings.moduleName) {
                continue;
            }
            if (FileNameOf(ParentOf(artifact.path)) != String("ohosTest")) {
                continue;
            }
            AddPackage(testPackages, artifact);
        }
        if (testPackages.IsEmpty()) {
            return FailStep(result, "install", String("The test package was not found after the build."));
        }
        for (size_t i = 0; i < testPackages.Count(); ++i) {
            packages.Push(testPackages[i]);
        }
        Array<String> paths;
        for (size_t i = 0; i < packages.Count(); ++i) {
            paths.Push(packages[i].path);
        }

        if (cancellation.IsSignaled()) {
            return FailStep(result, "install", String("The operation was cancelled."));
        }

        const HdcClient client(configuration, &cancellation);
        const AppClient apps(client, testSettings.serial);

        progress.Report(String("Installing"));
        String ignoredProblem;
        (void)apps.Stop(testSettings.project.bundleName, ignoredProblem);
        if (!apps.Install(paths, problem)) {
            return FailStep(result, "install", problem);
        }
        result.Set(String("packages"), TextArrayToJson(paths));
        if (cancellation.IsSignaled()) {
            return FailStep(result, "run", String("The operation was cancelled."));
        }

        progress.Report(String("Running"));
        const String bundleName = testSettings.project.bundleName;
        String command = String("aa test -b ") + bundleName + String(" -m ") +
            testSettings.testModuleName + String(" -s unittest OpenHarmonyTestRunner");
        if (!testSettings.scope.IsEmpty()) {
            command.Append(" -s class ");
            command.Append(QuoteShellArgument(testSettings.scope));
        }
        command.Append(" -s timeout ");
        command.Append(String::FromInteger(testSettings.caseTimeoutSeconds * 1000));

        const uint32_t runTimeoutMilliseconds = static_cast<uint32_t>(testSettings.timeoutSeconds * 1000);
        HdcOutcome outcome = client.Shell(testSettings.serial, String("power-shell wakeup >/dev/null 2>&1; ") + command,
                                          runTimeoutMilliseconds);
        if (outcome.output.Contains(String(screenLockedCode))) {
            outcome = client.Shell(testSettings.serial, String(unlockCommandPrefix) + command, runTimeoutMilliseconds);
            if (outcome.output.Contains(String(screenLockedCode))) {
                (void)apps.Stop(testSettings.project.bundleName, ignoredProblem);
                return FailStep(result, "run", String("The screen of the device is locked. Unlock it and try again."));
            }
        }
        if (!outcome.succeeded) {
            (void)apps.Stop(testSettings.project.bundleName, ignoredProblem);
            return FailStep(result, "run", outcome.problem);
        }

        const TestReport report = ParseDeviceTestReport(outcome.output);
        return AnswerReport(report, testSettings.includePassed, true, testSettings.scope, result);
    }

    const Configuration& configuration;
    TestRunSettings testSettings;
};

class TestRunTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "test_run",
            "Run tests",
            "Builds and runs the tests of a module and returns every failed case with message and stack. where=local runs "
            "src/test on this computer, where=device runs src/ohosTest on a device. Work that needs longer than waitSeconds "
            "returns a jobId.",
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
        const bool onDevice = arguments.GetText(String("where")) == String("device");
        if (onDevice && project.bundleName.IsEmpty()) {
            return ToolResult::Failure(String("The project has no bundle name in AppScope/app.json5."));
        }

        String scope;
        const JsonValue* casesMember = arguments.Find(String("cases"));
        if (casesMember != nullptr && casesMember->IsArray()) {
            for (size_t i = 0; i < casesMember->Count(); ++i) {
                const String name = casesMember->ItemAt(i).AsText();
                if (!IsValidCaseName(name)) {
                    return ToolResult::Failure(String("The name of the case is not valid: ") + name);
                }
                if (i > 0) {
                    scope.AppendCharacter(',');
                }
                scope.Append(name);
            }
        }

        const String product = arguments.GetText(String("product"));
        if (!product.IsEmpty() && !project.products.IsEmpty() && !HasProduct(project, product)) {
            return ToolResult::Failure(String("The project has no product named ") + product + String("."));
        }

        const String testDirectory = onDevice ? String(ohosTestDirectory) : String(localTestDirectory);
        const String testDirectoryLabel = onDevice ? String("src/ohosTest") : String("src/test");
        String moduleName = arguments.GetText(String("module"));
        const ProjectModule* selected = nullptr;
        if (!moduleName.IsEmpty()) {
            selected = FindModule(project, moduleName);
            if (selected == nullptr) {
                return ToolResult::Failure(String("The project has no module named ") + moduleName + String("."));
            }
            if (!DirectoryExists(JoinPath(selected->path, testDirectory))) {
                return ToolResult::Failure(
                    String("The module ") + moduleName + String(" has no directory ") + testDirectoryLabel + String("."));
            }
        } else {
            Array<String> candidates;
            for (size_t i = 0; i < project.modules.Count(); ++i) {
                if (DirectoryExists(JoinPath(project.modules[i].path, testDirectory))) {
                    candidates.Push(project.modules[i].name);
                }
            }
            if (candidates.IsEmpty()) {
                return ToolResult::Failure(String("No module has a directory ") + testDirectoryLabel + String("."));
            }
            if (candidates.Count() > 1) {
                return ToolResult::Failure(
                    String("Several modules have tests; choose one with module: ") + JoinNames(candidates));
            }
            selected = FindModule(project, candidates[0]);
            if (selected == nullptr) {
                return ToolResult::Failure(String("The project has no module named ") + candidates[0] + String("."));
            }
            moduleName = candidates[0];
        }

        String testModuleName;
        if (onDevice) {
            testModuleName = ReadTestModuleName(selected->path);
            if (testModuleName.IsEmpty()) {
                return ToolResult::Failure(String("src/ohosTest/module.json5 has no valid module name."));
            }
        }
        const String modulePath = selected->path;
        const String moduleType = selected->type;

        if (!PrepareBuildEnvironment(*context.configuration, problem)) {
            return ToolResult::Failure(problem);
        }

        String serial;
        if (onDevice) {
            const HdcClient client(*context.configuration, context.cancellation);
            if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
                return ToolResult::Failure(problem);
            }
        }

        TestRunSettings settings;
        settings.project = project;
        settings.moduleName = moduleName;
        settings.modulePath = modulePath;
        settings.moduleType = moduleType;
        settings.productName = product.IsEmpty() ? String("default") : product;
        settings.scope = scope;
        settings.onDevice = onDevice;
        settings.testModuleName = testModuleName;
        settings.serial = serial;
        settings.includePassed = arguments.GetBoolean(String("includePassed"), false);
        settings.caseTimeoutSeconds = arguments.GetInteger(String("caseTimeoutSeconds"), 15);
        settings.timeoutSeconds = arguments.GetInteger(String("timeoutSeconds"), 600);

        const String title = (onDevice ? String("Device tests of ") : String("Local tests of ")) + moduleName;
        const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), 50);
        return StartJob(
            context,
            title,
            OwnedPointer<JobTask>(new TestRunTask(*context.configuration, settings)),
            waitSeconds);
    }
};

}  // namespace

OwnedPointer<Tool> CreateTestRunTool() {
    return OwnedPointer<Tool>(new TestRunTool());
}

}  // namespace HarmonyMcp
