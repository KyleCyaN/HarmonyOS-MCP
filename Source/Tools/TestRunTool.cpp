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
#include "Core/WideString.h"
#include "Tools/ProjectBuildTool.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const size_t maximumTestModuleFileBytes = 1048576;
const size_t maximumLocalReportBytes = 16777216;
const size_t maximumCaseNameBytes = 200;
const uint32_t testInstallTimeoutMilliseconds = 30 * 60 * 1000;
const char* const ohosTestDirectory = "src\\ohosTest";
const char* const localTestDirectory = "src\\test";
const char* const unlockCommandPrefix = "uitest uiInput dircFling 2; sleep 2; ";

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one project root is configured.\"},"
    "\"where\":{\"type\":\"string\",\"enum\":[\"local\",\"device\"],\"description\":\"Default local.\"},"
    "\"module\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Default: the only module that has such tests.\"},"
    "\"product\":{\"type\":\"string\",\"minLength\":1,\"description\":\"One product directory name. Default: default.\"},"
    "\"cases\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":50,\"items\":{\"type\":\"string\"},\"description\":\"Suites or single cases, for example [\\\"LoginSuite\\\", \\\"CartSuite#adds\\\"]. Default: all.\"},"
    "\"includePassed\":{\"type\":\"boolean\",\"description\":\"List the passed cases too. Default false.\"},"
    "\"caseTimeoutSeconds\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":600,\"description\":\"Limit for one case on a device. Default 15.\"},"
    "\"timeoutSeconds\":{\"type\":\"integer\",\"minimum\":10,\"maximum\":3600,\"description\":\"Local: whole hvigor test command including build. Device: test run after build. Default 600.\"},"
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
    String bundleName;
    String testModuleName;
    String serial;
    LocalDeviceIdentity identity;
    bool includePassed = false;
    int64_t caseTimeoutSeconds = 15;
    int64_t timeoutSeconds = 600;
};

bool FailStep(JsonValue& result, const char* step, const String& problem) {
    result.SetText(String("step"), String(step));
    result.SetText(String("problem"), problem);
    return false;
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

bool IsProductDirectory(const String& project, const String& name) {
    if (name.IsEmpty() || name != name.Trim() || name.EndsWith(".") || name != FileNameOf(name)) {
        return false;
    }
    for (size_t i = 0; i < name.Length(); ++i) {
        if (static_cast<unsigned char>(name[i]) < 32) {
            return false;
        }
    }
    const String stem = name.Substring(0, name.IndexOf(".")).Trim().ToLower();
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        (stem.Length() == 4 && (stem.StartsWith("com") || stem.StartsWith("lpt")) && stem[3] >= '1' && stem[3] <= '9')) {
        return false;
    }
    const String path = JoinPath(project, name);
    return NormalizePath(path) == path;
}

// The path may have been redirected since CheckWritePath. Check the actual file that
// will be read or deleted and reject alternate hard links, reparse points and directories.
bool IsExpectedReport(HANDLE file, const String& path, BY_HANDLE_FILE_INFORMATION& info) {
    if (!GetFileInformationByHandle(file, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
        return false;
    }
    const WideString expected(path.StartsWith("\\\\") ? String("\\\\?\\UNC\\") + path.Substring(2) : String("\\\\?\\") + path);
    Array<wchar_t> actual;
    actual.Reserve(expected.Length() + 1);
    const DWORD length = GetFinalPathNameByHandleW(file, actual.Data(), static_cast<DWORD>(expected.Length() + 1),
                                                  FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    return length != 0 && length == expected.Length() &&
        CompareStringOrdinal(actual.Data(), -1, expected.Data(), -1, TRUE) == CSTR_EQUAL;
}

enum class ReportAction { RemovePrevious, ReadCurrent };

bool AccessLocalReport(const Configuration& configuration, const TestRunSettings& settings, ReportAction action,
                       String& text, bool& found, String& problem) {
    found = false;
    text.Clear();
    String resultFile;
    const String directory = JoinPath(JoinPath(settings.modulePath, ".test"), settings.productName);
    const String expected = JoinPath(directory, "intermediates\\test\\coverage_data\\test_result.txt");
    if (!configuration.CheckWritePath(expected, resultFile, problem)) {
        return false;
    }
    if (!SamePath(expected, resultFile) || !IsPathInside(resultFile, settings.project.directory)) {
        problem = "The local test report path was redirected outside its expected location.";
        return false;
    }

    const bool removePrevious = action == ReportAction::RemovePrevious;
    const String failure = removePrevious ? "Cannot remove the previous test report: " : "Cannot read the test report: ";
    const WideString native(ExtendedPath(resultFile));
    const DWORD access = removePrevious ? (DELETE | FILE_READ_ATTRIBUTES) : GENERIC_READ;
    const HANDLE file = CreateFileW(native.Data(), access,
                                    FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        problem = failure + DescribeSystemError(error);
        return false;
    }
    found = true;
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!IsExpectedReport(file, resultFile, info)) {
        problem = failure + "the file is linked, redirected or cannot be verified.";
    } else if (removePrevious) {
        FILE_DISPOSITION_INFO disposition = {TRUE};
        if (!SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition))) {
            problem = failure + DescribeSystemError(GetLastError());
        }
    } else if (info.nFileSizeHigh != 0 || info.nFileSizeLow > maximumLocalReportBytes) {
        problem = failure + DescribeSystemError(ERROR_FILE_TOO_LARGE);
    } else if (info.nFileSizeLow != 0) {
        Array<char> buffer;
        buffer.Reserve(info.nFileSizeLow);
        DWORD received = 0;
        if (!ReadFile(file, buffer.Data(), info.nFileSizeLow, &received, nullptr)) {
            problem = failure + DescribeSystemError(GetLastError());
        } else if (received != info.nFileSizeLow) {
            problem = failure + "incomplete read.";
        } else {
            text = String(buffer.Data(), received);
        }
    }
    CloseHandle(file);
    return problem.IsEmpty();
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
String ReadTestModuleName(const Configuration& configuration, const String& modulePath) {
    const String path = JoinPath(JoinPath(modulePath, String(ohosTestDirectory)), String("module.json5"));
    String resolved;
    String problem;
    if (!configuration.CheckReadPath(path, resolved, problem) || !SamePath(resolved, path)) {
        return String();
    }
    String content;
    uint32_t systemError = 0;
    if (!ReadWholeFile(resolved, maximumTestModuleFileBytes, content, systemError)) {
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

// A dependency install can change the module mapping. Check it again before
// deleting an old report, launching hvigor or accepting a new report.
bool CheckTestProject(const Configuration& configuration, const TestRunSettings& settings, String& problem) {
    ProjectModel current;
    if (!ReloadProject(configuration, settings.project.directory, true, current, problem)) {
        return false;
    }
    const ProjectModule* module = FindModule(current, settings.moduleName);
    if (!module || !SameBuildScope(settings.project, current, settings.productName) ||
        (!current.products.IsEmpty() && !HasProduct(current, settings.productName))) {
        problem = "The selected product or test module changed.";
        return false;
    }
    const String expected = JoinPath(module->path, settings.onDevice ? ohosTestDirectory : localTestDirectory);
    String checked;
    if (!configuration.CheckReadPath(expected, checked, problem) || !SamePath(expected, checked) || !DirectoryExists(checked)) {
        problem = "The test source directory is missing or redirected.";
        return false;
    }
    if (settings.onDevice && ReadTestModuleName(configuration, module->path) != settings.testModuleName) {
        problem = "The app or test module changed during the build.";
        return false;
    }
    return true;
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
    const ProcessResult installResult = RunNode(
        configuration, configuration.OhpmScriptPath(), installArguments, projectDirectory, &cancellation,
        testInstallTimeoutMilliseconds);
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
    if (installResult.outputTruncated) {
        result.SetText("problem", "ohpm output was truncated. Cannot verify the installation.");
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

// Hypium joins nested suite names with dots. "A" includes "A.Child", but
// not "Another", and a single-case selector always needs an exact match.
bool WasRun(const TestReport& report, const String& selector) {
    const size_t hash = selector.IndexOf("#");
    const String suite = selector.Substring(0, hash);
    const String nested = suite + ".";
    const String name = hash == String::notFound ? String() : selector.Substring(hash + 1);
    for (const auto& item : report.cases) {
        if (item.outcome == "ignored" || item.outcome == "unfinished") {
            continue;
        }
        if (hash == String::notFound ? item.suite == suite || item.suite.StartsWith(nested)
                                     : item.suite == suite && item.name == name) {
            return true;
        }
    }
    return false;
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
    if (!scope.IsEmpty()) {
        Array<String> missing;
        for (const auto& selector : scope.Split(',')) {
            if (!WasRun(report, selector)) {
                missing.Push(selector);
            }
        }
        if (!missing.IsEmpty()) {
            result.Set("missingCases", TextArrayToJson(missing));
            return FailStep(result, "run", String("Requested suites or cases did not run: ") + JoinNames(missing));
        }
    }
    if (report.cases.IsEmpty()) {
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


class TestRunTask : public JobTask {
public:
    TestRunTask(const Configuration& toolConfiguration, const TestRunSettings& settings)
        : configuration(toolConfiguration), testSettings(settings) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText(String("module"), testSettings.moduleName);
        result.SetText(String("where"), testSettings.onDevice ? String("device") : String("local"));
        String problem;
        if (!CheckTestProject(configuration, testSettings, problem)) {
            return FailStep(result, "prepare", problem);
        }
        if (testSettings.onDevice) {
            result.SetText("app", testSettings.bundleName);
            if (!testSettings.identity.Verify(problem)) {
                return FailStep(result, "prepare", problem);
            }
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

        String reportText;
        bool found = false;
        String problem;
        if (!CheckTestProject(configuration, testSettings, problem)) {
            return FailStep(result, "run", problem);
        }
        if (cancellation.IsSignaled()) {
            return FailStep(result, "run", "The operation was cancelled.");
        }
        if (!AccessLocalReport(configuration, testSettings, ReportAction::RemovePrevious, reportText, found, problem)) {
            return FailStep(result, "run", problem);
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
            static_cast<uint32_t>(testSettings.timeoutSeconds * 1000);
        const ProcessResult runResult = RunNode(
            configuration, configuration.HvigorScriptPath(), runArguments, testSettings.project.directory, &cancellation,
            timeoutMilliseconds);
        if (runResult.status != ProcessStatus::Completed) {
            if (runResult.status == ProcessStatus::Cancelled) {
                return FailStep(result, "run", String("The operation was cancelled."));
            }
            if (runResult.status == ProcessStatus::TimedOut) {
                return FailStep(result, "run", String("The tests did not end in time."));
            }
            return FailStep(result, "run", String("hvigor could not be started: ") + DescribeSystemError(runResult.systemError));
        }

        if (runResult.outputTruncated) {
            result.SetBoolean("truncated", true);
            return FailStep(result, "run", "hvigor output was truncated. Cannot verify the test run.");
        }
        // The build may have recreated any of the directories below the module.
        if (!CheckTestProject(configuration, testSettings, problem) ||
            !AccessLocalReport(configuration, testSettings, ReportAction::ReadCurrent, reportText, found, problem)) {
            return FailStep(result, "run", problem);
        }
        const BuildReport buildReport = ParseBuildOutput(runResult.output, runResult.errorOutput, runResult.exitCode == 0);
        if (found) {
            const TestReport report = ParseLocalTestReport(reportText);
            result.SetInteger("exitCode", runResult.exitCode);
            if (!AnswerReport(report, testSettings.includePassed, false, testSettings.scope, result)) {
                return false;
            }
            if (runResult.exitCode != 0 || buildReport.explicitFailure) {
                result.Set("problems", ProblemsToJson(buildReport.problems, 50));
                return FailStep(result, "run", String("hvigor failed despite a passing test report."));
            }
            return true;
        }

        result.Set(String("problems"), ProblemsToJson(buildReport.problems, 50));
        if (!buildReport.succeeded) {
            return FailStep(result, "build", String("The tests could not be built."));
        }
        return FailStep(result, "run", String("hvigor wrote no test result."));
    }

    bool RunOnDevice(const Event& cancellation, JobProgress& progress, JsonValue& result) {
        const bool installDependencies =
            !DirectoryExists(JoinPath(testSettings.project.directory, String("oh_modules")));

        Array<BuildArtifact> packages;
        if (testSettings.moduleType != String("har")) {
            BuildSettings packageBuild;
            packageBuild.projectDirectory = testSettings.project.directory;
            packageBuild.kind = String("hap");
            packageBuild.productName = testSettings.productName;
            packageBuild.mode = String("debug");
            packageBuild.installDependencies = installDependencies;
            JsonValue buildResult;
            if (!RunBuild(configuration, packageBuild, cancellation, progress, buildResult, &packages)) {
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
        Array<BuildArtifact> testPackages;
        if (!RunBuild(configuration, testBuild, cancellation, progress, testBuildResult, &testPackages)) {
            result.SetText(String("step"), String("build"));
            result.Set(String("build"), Move(testBuildResult));
            return false;
        }

        String problem;
        for (size_t i = 0; i < testPackages.Count(); ++i) {
            packages.Push(testPackages[i]);
        }
        Array<String> paths;
        if (!CheckTestProject(configuration, testSettings, problem) ||
            !CheckInstallPackages(configuration, testSettings.project.directory, packages, paths, problem) ||
            !testSettings.identity.Verify(problem)) {
            return FailStep(result, "install", problem);
        }

        if (cancellation.IsSignaled()) {
            return FailStep(result, "install", String("The operation was cancelled."));
        }

        const HdcClient client(configuration, &cancellation, &testSettings.identity);
        const AppClient apps(client, testSettings.serial, &testSettings.identity);
        const String& bundleName = testSettings.bundleName;

        progress.Report(String("Installing"));
        String ignoredProblem;
        (void)apps.Stop(bundleName, ignoredProblem);
        {
            InstallSnapshot snapshot;
            if (!CheckTestProject(configuration, testSettings, problem) ||
                !snapshot.Prepare(configuration, testSettings.project.directory, packages, problem) ||
                !apps.Install(snapshot.Paths(), problem)) {
                return FailStep(result, "install", problem);
            }
        }
        result.Set(String("packages"), TextArrayToJson(paths));
        if (cancellation.IsSignaled()) {
            return FailStep(result, "run", String("The operation was cancelled."));
        }

        progress.Report(String("Running"));
        String command = String("aa test -b ") + bundleName + String(" -m ") +
            testSettings.testModuleName + String(" -s unittest OpenHarmonyTestRunner");
        if (!testSettings.scope.IsEmpty()) {
            command.Append(" -s class ");
            command.Append(QuoteShellArgument(testSettings.scope));
        }
        command.Append(" -s timeout ");
        command.Append(String::FromInteger(testSettings.caseTimeoutSeconds * 1000));

        const uint32_t runTimeoutMilliseconds = static_cast<uint32_t>(testSettings.timeoutSeconds * 1000);
        if (!testSettings.identity.Verify(problem)) {
            return FailStep(result, "run", problem);
        }
        const uint64_t deadline = GetTickCount64() + runTimeoutMilliseconds;
        HdcOutcome outcome = client.Shell(testSettings.serial, String("power-shell wakeup >/dev/null 2>&1; ") + command,
                                          runTimeoutMilliseconds);
        if (outcome.succeeded && IsScreenLockedError(outcome.output)) {
            if (cancellation.IsSignaled()) {
                return FailStep(result, "run", "The operation was cancelled.");
            }
            if (!testSettings.identity.Verify(problem)) {
                return FailStep(result, "run", problem);
            }
            const uint64_t now = GetTickCount64();
            if (now >= deadline) {
                return FailStep(result, "run", "The tests did not end in time.");
            }
            outcome = client.Shell(testSettings.serial, String(unlockCommandPrefix) + command, static_cast<uint32_t>(deadline - now));
            if (outcome.succeeded && IsScreenLockedError(outcome.output)) {
                return FailStep(result, "run", "The screen of the device is locked. Unlock it and try again.");
            }
        }
        if (!outcome.succeeded || cancellation.IsSignaled()) {
            // Interrupting local hdc may leave aa test running on the device.
            // Keep the reservation through cleanup, independent of cancellation.
            if (outcome.started) {
                const HdcClient cleanup = client.ForCleanup();
                String cleanupProblem;
                if (!AppClient(cleanup, testSettings.serial, &testSettings.identity).Stop(bundleName, cleanupProblem, 3000)) {
                    result.SetText("cleanupProblem", cleanupProblem);
                }
            }
            return FailStep(result, "run", cancellation.IsSignaled() ? String("The operation was cancelled.") : outcome.problem);
        }

        if (!testSettings.identity.Verify(problem)) {
            return FailStep(result, "run", problem);
        }
        const TestReport report = ParseDeviceTestReport(outcome.output);
        return AnswerReport(report, testSettings.includePassed, true, testSettings.scope, result);
    }

    const Configuration& configuration;
    TestRunSettings testSettings;
};

class TestRunTool : public Tool {
    PortOwnerFunction findOwner;
public:
    explicit TestRunTool(PortOwnerFunction lookup) : findOwner(lookup) {}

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
        const bool onDevice = arguments.GetText(String("where")) == String("device");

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
        if (arguments.Find("product") != nullptr && !IsProductDirectory(project.directory, product)) {
            return ToolResult::Failure("The product must be a single valid directory name.");
        }
        if (!product.IsEmpty() && !project.products.IsEmpty() && !HasProduct(project, product)) {
            return ToolResult::Failure(String("The project has no product named ") + product + String("."));
        }
        const String bundle = ProductBundleName(project, product);
        if (onDevice && !IsValidBundleName(bundle)) {
            return ToolResult::Failure("The selected product has no valid bundle name.");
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
            testModuleName = ReadTestModuleName(*context.configuration, selected->path);
            if (testModuleName.IsEmpty()) {
                return ToolResult::Failure(String("src/ohosTest/module.json5 has no valid module name."));
            }
        }
        const String modulePath = selected->path;
        const String moduleType = selected->type;

        if (!PrepareBuildEnvironment(*context.configuration, problem)) {
            return ToolResult::Failure(problem);
        }

        TestRunSettings settings;
        String serial;
        if (onDevice) {
            const HdcClient client(*context.configuration, context.cancellation);
            if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem) ||
                !settings.identity.Capture(serial, problem, findOwner)) {
                return ToolResult::Failure(problem);
            }
        }

        settings.bundleName = bundle;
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
            waitSeconds, project.directory, serial);
    }
};

}  // namespace

OwnedPointer<Tool> CreateTestRunTool(PortOwnerFunction findOwner) {
    return OwnedPointer<Tool>(new TestRunTool(findOwner));
}

}  // namespace HarmonyMcp
