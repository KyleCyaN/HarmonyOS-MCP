#include "Tools/ProjectBuildTool.h"

#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/WideString.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

#include <windows.h>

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
        if (processResult.outputTruncated) {
            return String(programName) + " output was truncated. Cannot verify the build result.";
        }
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
            if (kind != "app" && !TargetsProduct(*module, targetName.IsEmpty() ? String("default") : targetName, productName)) {
                return ToolResult::Failure(String("The module target is not associated with the selected product: ") + moduleName);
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
        return StartJob(context, title, OwnedPointer<JobTask>(new BuildTask(*context.configuration, settings)), waitSeconds, project.directory);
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

namespace {

bool ScanOutputs(const Configuration& configuration, const BuildSettings& settings, ProjectModel& project,
                 Array<BuildArtifact>& outputs, String& problem) {
    if (!ReloadProject(configuration, settings.projectDirectory, true, project, problem)) {
        return false;
    }
    // Keep the original declarations intact for the post-build scope check.
    ProjectModel scan = project;
    // ohosTest is implicit in most project profiles.
    if (!settings.moduleName.IsEmpty() && settings.kind != "app") {
        for (auto& module : scan.modules) {
            if (module.name == settings.moduleName) {
                if (settings.targetName == "ohosTest" && !ContainsText(module.targets, "ohosTest")) {
                    module.targets.Push(settings.targetName);
                } else if (module.targets.IsEmpty() && settings.targetName != "default") {
                    module.targets.Push(settings.targetName);
                    TargetProducts implicit;
                    implicit.target = settings.targetName;
                    implicit.products.Push(settings.productName);
                    module.targetProducts.Push(Move(implicit));
                }
            }
        }
    }
    Array<BuildArtifact> found;
    if (!FindBuildArtifacts(scan, settings.productName, found, problem)) {
        return false;
    }
    for (const auto& file : found) {
        if (settings.kind != "app" && !settings.moduleName.IsEmpty() &&
            (file.module != settings.moduleName || file.target != settings.targetName)) {
            continue;
        }
        if (file.target == "ohosTest" && settings.targetName != "ohosTest") {
            continue;
        }
        if (file.kind == settings.kind || (settings.kind == "hap" && file.kind == "hsp" && settings.targetName != "ohosTest")) {
            outputs.Push(file);
        }
    }
    return true;
}

bool Unchanged(const BuildArtifact& file, const Array<BuildArtifact>& before) {
    for (const auto& old : before) {
        if (SameBuildOutput(old, file)) {
            return true;
        }
    }
    return false;
}

bool PackagingUpToDate(const Array<String>& lines, const BuildArtifact& file) {
    if (file.kind != "hap" && file.kind != "hsp" && file.kind != "har" && file.kind != "app") {
        return false;
    }
    const String suffix = file.kind == "hap" ? "Hap" : file.kind == "hsp" ? "Hsp" : file.kind == "har" ? "Har" : "App";
    const String packageName = String("Package") + suffix;
    const String signName = file.kind == "har" ? String("PackageSignHar") : String("Sign") + suffix;
    // Module tasks use :entry:default@PackageHap or :entry@default:PackageHap.
    // APP tasks belong to the project root, not to any particular module.
    const String prefix = String("UP-TO-DATE :") + file.module;
    const String task = file.kind == "app" ? prefix + ":" : prefix + ":" + file.target + "@";
    const String alternate = file.kind == "app" ? prefix : prefix + "@" + file.target + ":";
    bool packaged = false;
    bool signedOutput = !file.isSigned;
    for (const auto& line : lines) {
        const String text = line.Trim();
        const size_t offset = text.IndexOf("UP-TO-DATE ");
        if (offset == String::notFound || (offset != 0 && text.Substring(0, offset).Trim() != "> hvigor")) {
            continue;
        }
        String item = text.Substring(offset);
        if (item.EndsWith("...")) {
            item = item.Substring(0, item.Length() - 3);
        }
        packaged = packaged || item == task + packageName || item == alternate + packageName;
        signedOutput = signedOutput || item == task + signName || item == alternate + signName;
    }
    return packaged && signedOutput;
}

bool IsSignatureOf(const BuildArtifact& signedFile, const BuildArtifact& unsignedFile) {
    const String suffix = String("-signed.") + signedFile.kind;
    if (!signedFile.isSigned || unsignedFile.isSigned || signedFile.module != unsignedFile.module ||
        signedFile.target != unsignedFile.target || signedFile.kind != unsignedFile.kind || !signedFile.path.ToLower().EndsWith(suffix)) {
        return false;
    }
    const String base = signedFile.path.Substring(0, signedFile.path.Length() - suffix.Length());
    return SamePath(unsignedFile.path, base + "-unsigned." + signedFile.kind) ||
        (signedFile.kind == "har" && SamePath(unsignedFile.path, base + ".har"));
}

bool SamePackagePair(const BuildArtifact& left, const BuildArtifact& right) {
    const BuildArtifact& signedFile = left.isSigned ? left : right;
    const BuildArtifact& unsignedFile = left.isSigned ? right : left;
    // RunBuild only passes cached signed outputs after verifying both Package and Sign tasks.
    // A restored cache can change both files without producing a current signature.
    return left.fresh == right.fresh && signedFile.modifiedTime >= unsignedFile.modifiedTime &&
        IsSignatureOf(signedFile, unsignedFile);
}

bool AppliesToProduct(const ProjectModule& module, const String& product) {
    if (module.targets.IsEmpty()) {
        return TargetsProduct(module, "default", product);
    }
    for (const auto& target : module.targets) {
        if (target != "ohosTest" && TargetsProduct(module, target, product)) {
            return true;
        }
    }
    return false;
}

bool SameNames(const Array<String>& left, const Array<String>& right) {
    if (left.Count() != right.Count()) {
        return false;
    }
    for (const String& name : left) {
        if (!ContainsText(right, name)) {
            return false;
        }
    }
    for (const String& name : right) {
        if (!ContainsText(left, name)) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool SameBuildOutput(const BuildArtifact& first, const BuildArtifact& second) {
    // Attribute changes alone do not prove that a package task ran. Keep
    // ChangeTime in the stricter delivery check in SameArtifact.
    return first.volumeSerial == second.volumeSerial && first.fileIndex == second.fileIndex &&
        first.modifiedTime == second.modifiedTime && first.byteCount == second.byteCount && SamePath(first.path, second.path);
}

bool SameBuildScope(const ProjectModel& before, const ProjectModel& after, const String& product) {
    if (!SamePath(before.directory, after.directory) || before.modules.Count() != after.modules.Count() ||
        ProductBundleName(before, product) != ProductBundleName(after, product)) {
        return false;
    }
    for (const auto& original : before.modules) {
        const ProjectModule* current = FindModule(after, original.name);
        if (!current || original.type != current->type || original.deliveryWithInstall != current->deliveryWithInstall ||
            !SamePath(original.path, current->path) || !SameNames(original.targets, current->targets) ||
            original.targetProducts.Count() != current->targetProducts.Count()) {
            return false;
        }
        for (const auto& mapping : original.targetProducts) {
            bool matched = false;
            for (const auto& next : current->targetProducts) {
                if (mapping.target == next.target && SameNames(mapping.products, next.products)) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                return false;
            }
        }
    }
    return true;
}

bool CheckRequiredPackages(const ProjectModel& project, const String& product, const Array<BuildArtifact>& packages, String& problem) {
    problem.Clear();
    for (const auto& file : packages) {
        const ProjectModule* module = FindModule(project, file.module);
        if (module == nullptr || module->type == "har" || file.target == "ohosTest" ||
            !TargetsProduct(*module, file.target, product) ||
            (module->type == "shared" ? file.kind != "hsp" : file.kind != "hap")) {
            problem = String("Unexpected package for the selected module or product: ") + file.path;
            return false;
        }
    }
    bool possibleEntry = false;
    for (const auto& module : project.modules) {
        if (!AppliesToProduct(module, product)) {
            continue;
        }
        const bool required = module.type == "entry" ||
            (module.deliveryWithInstall && (module.type == "feature" || module.type == "shared"));
        const String kind = module.type == "shared" ? "hsp" : "hap";
        bool found = false;
        for (const auto& file : packages) {
            if (file.module == module.name && file.kind == kind && file.target != "ohosTest" &&
                TargetsProduct(module, file.target, product)) {
                found = true;
                break;
            }
        }
        if (required && !found) {
            problem = String("No current ") + kind + " package for required module " + module.name + ". Clean and rebuild the project.";
            return false;
        }
        // Profiles without module.json5 have no type information. Retain their existing HAP support.
        possibleEntry = possibleEntry || (found && (module.type == "entry" || module.type.IsEmpty()));
    }
    if (!possibleEntry) {
        problem = "No entry HAP was found for this product. Check the project modules and rebuild.";
        return false;
    }
    return true;
}

bool CheckInstallPath(const Configuration& configuration, const String& path, String& resolvedPath, String& problem) {
    if (!configuration.CheckReadPath(path, resolvedPath, problem)) {
        return false;
    }
    if (!FileExists(resolvedPath)) {
        problem = String("The file does not exist: ") + resolvedPath;
        return false;
    }
    const String extension = ExtensionOf(resolvedPath).ToLower();
    if (extension != ".hap" && extension != ".hsp") {
        problem = String("Only .hap and .hsp files can be installed: ") + resolvedPath;
        return false;
    }
    return true;
}

InstallSnapshot::~InstallSnapshot() {
    Release();
}

void InstallSnapshot::Release() noexcept {
    for (size_t i = pins.Count(); i > 0; --i) {
        CloseHandle(pins[i - 1]);
    }
    pins.Clear();
    paths.Clear();
}

bool InstallSnapshot::Prepare(const Configuration& configuration, const String& projectDirectory,
                              const Array<BuildArtifact>& packages, String& problem) {
    Release();
    if (packages.IsEmpty()) {
        problem = "No package was given.";
        return false;
    }
    InstallSnapshot pending;
    Array<String> pinnedDirectories;
    for (const auto& package : packages) {
        String path;
        if (!CheckInstallPath(configuration, package.path, path, problem)) {
            return false;
        }
        if ((!projectDirectory.IsEmpty() && !IsPathInside(path, projectDirectory)) || !SamePath(path, package.path) ||
            ExtensionOf(path).ToLower() != String(".") + package.kind) {
            problem = String("The package is outside the project, redirected or has the wrong type: ") + package.path;
            return false;
        }
        // Pin each ancestor from the volume root down. Holding a leaf alone
        // does not prevent a rename of a parent between two hdc transfers.
        Array<String> parents;
        for (String current = ParentOf(path); IsAbsolutePath(ParentOf(current)); current = ParentOf(current)) {
            if (ContainsText(pinnedDirectories, current)) {
                break;
            }
            parents.Push(current);
        }
        for (size_t i = parents.Count(); i > 0; --i) {
            const String& parent = parents[i - 1];
            const WideString native(ExtendedPath(parent));
            HANDLE directory = CreateFileW(native.Data(), FILE_READ_ATTRIBUTES | FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            BY_HANDLE_FILE_INFORMATION info = {};
            if (directory == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(directory, &info) ||
                (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY ||
                !SamePath(ResolveRealPath(parent), parent)) {
                if (directory != INVALID_HANDLE_VALUE) {
                    CloseHandle(directory);
                }
                problem = String("Cannot reserve the package directory: ") + parent;
                return false;
            }
            pending.pins.Push(directory);
            pinnedDirectories.Push(parent);
        }
        BuildArtifact current;
        current.path = path;
        HANDLE file = nullptr;
        if (!InspectArtifact(current, problem, &file)) {
            return false;
        }
        pending.pins.Push(file);
        if (!SameArtifact(current, package)) {
            problem = String("The selected package changed or cannot be verified: ") + path;
            return false;
        }
        pending.paths.Push(Move(path));
    }
    paths = Move(pending.paths);
    pins = Move(pending.pins);
    return true;
}

bool CheckInstallPackages(const Configuration& configuration, const String& projectDirectory,
                          const Array<BuildArtifact>& packages, Array<String>& paths, String& problem) {
    paths.Clear();
    InstallSnapshot checked;
    if (!checked.Prepare(configuration, projectDirectory, packages, problem)) {
        return false;
    }
    paths = checked.Paths();
    return true;
}

bool SelectPackages(const Array<BuildArtifact>& candidates, Array<BuildArtifact>& packages, String& problem) {
    packages.Clear();
    bool hasHap = false;
    for (const auto& candidate : candidates) {
        if (candidate.kind != "hap" && candidate.kind != "hsp") {
            continue;
        }
        hasHap = hasHap || candidate.kind == "hap";
        bool paired = false;
        for (auto& selected : packages) {
            if (selected.module != candidate.module || selected.kind != candidate.kind) {
                continue;
            }
            if (!SamePackagePair(selected, candidate)) {
                problem = String("Ambiguous packages. Clean the output or select a single target: ") + selected.path + ", " + candidate.path;
                return false;
            }
            if (candidate.isSigned) {
                selected = candidate;
            }
            paired = true;
            break;
        }
        if (!paired) {
            packages.Push(candidate);
        }
    }
    if (!hasHap) {
        problem = "No HAP file was found. Clean the project and rebuild it.";
    }
    return hasHap;
}

bool RunBuild(const Configuration& configuration, const BuildSettings& settings, const Event& cancellation, JobProgress& progress,
              JsonValue& result, Array<BuildArtifact>* packages) {
    result = JsonValue::NewObject();
    result.SetBoolean(String("succeeded"), false);
    result.SetText(String("kind"), settings.kind);
    result.SetText(String("mode"), settings.mode);
    result.SetText(String("product"), settings.productName);

    String problem;
    ProjectModel requested;
    if (packages != nullptr) {
        packages->Clear();
    }
    if (settings.installDependencies) {
        if (!ReloadProject(configuration, settings.projectDirectory, true, requested, problem)) {
            result.SetText("problem", problem);
            return false;
        }
        progress.Report(String("Installing dependencies"));
        Array<String> installArguments;
        installArguments.Push(String("install"));
        installArguments.Push(String("--all"));
        const ProcessResult installResult = RunNode(
            configuration, configuration.OhpmScriptPath(), installArguments, settings.projectDirectory, &cancellation, 30 * 60 * 1000);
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

    Array<BuildArtifact> before;
    ProjectModel project;
    if (!ScanOutputs(configuration, settings, project, before, problem)) {
        result.SetText("problem", problem);
        return false;
    }
    if (settings.installDependencies && !SameBuildScope(requested, project, settings.productName)) {
        result.SetText("problem", "The project or build targets changed while installing dependencies.");
        return false;
    }
    progress.Report(String("Building"));
    const Array<String> buildArguments = MakeBuildArguments(settings);
    const ProcessResult buildResult = RunNode(
        configuration, configuration.HvigorScriptPath(), buildArguments, settings.projectDirectory, &cancellation, 60 * 60 * 1000);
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

    Array<BuildArtifact> after;
    ProjectModel built;
    if (!ScanOutputs(configuration, settings, built, after, problem) || !SameBuildScope(project, built, settings.productName)) {
        if (problem.IsEmpty()) {
            problem = "The project or build targets changed during the build. Retry with a stable project.";
        }
        result.SetText("problem", problem);
        result.SetBoolean("succeeded", false);
        return false;
    }
    Array<BuildArtifact> current;
    const Array<String> lines = StripTerminalCodes(buildResult.output + "\n" + buildResult.errorOutput).SplitLines();
    for (const auto& file : after) {
        if (!Unchanged(file, before)) {
            current.Push(file);
            current.Last().fresh = true;
            continue;
        }
        // A fresh output supersedes cached siblings only within its own target.
        bool replaced = false;
        for (const auto& other : after) {
            if (other.module == file.module && other.target == file.target && other.kind == file.kind && !Unchanged(other, before)) {
                replaced = true;
                break;
            }
        }
        if (replaced) {
            continue;
        }
        if (PackagingUpToDate(lines, file)) {
            current.Push(file);
        }
    }
    // A sign-only rebuild can suppress the cached unsigned sibling. Check
    // all selected signatures against the full scan, including project_build.
    for (const auto& file : current) {
        if (!file.isSigned) {
            continue;
        }
        for (const auto& input : after) {
            if (file.modifiedTime < input.modifiedTime && IsSignatureOf(file, input)) {
                result.SetBoolean("succeeded", false);
                result.SetText("problem", String("The signed package predates its input: ") + file.path);
                return false;
            }
        }
    }
    result.Set("artifacts", ArtifactsToJson(current, settings.kind));
    if (packages != nullptr && (!SelectPackages(current, *packages, problem) ||
        (settings.targetName != "ohosTest" && !CheckRequiredPackages(project, settings.productName, *packages, problem)))) {
        packages->Clear();
        result.SetBoolean("succeeded", false);
        result.SetText("problem", problem);
        return false;
    }
    if (result.Find("artifacts")->Count() == 0) {
        result.SetText("hint", "No output could be attributed to this build. Check project_info or clean and rebuild.");
    }
    return true;
}

OwnedPointer<Tool> CreateProjectBuildTool() {
    return OwnedPointer<Tool>(new ProjectBuildTool());
}

}  // namespace HarmonyMcp
