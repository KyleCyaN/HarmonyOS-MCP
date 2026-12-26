#include "Adapters/ProjectModel.h"

#include "Core/FileSystem.h"
#include "Core/Json5.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr size_t maximumProjectFileBytes = 4 * 1024 * 1024;

bool ReadProjectFile(const String& path, JsonValue& value, String& problem) {
    if (!SamePath(ResolveRealPath(path), path)) {
        problem = String("The project file was redirected or could not be verified: ") + path;
        return false;
    }
    String content;
    uint32_t systemError = 0;
    if (!ReadWholeFile(path, maximumProjectFileBytes, content, systemError)) {
        problem = String("Cannot read ") + path + String(": ") + DescribeSystemError(systemError);
        return false;
    }
    JsonParseError parseError;
    if (!ParseJson5(content, value, parseError)) {
        problem = String::Format(
            "%s is not valid JSON5: %s at byte %zu",
            path.Data(),
            parseError.message.Data(),
            parseError.byteOffset);
        return false;
    }
    if (!value.IsObject()) {
        problem = path + String(" must contain an object");
        return false;
    }
    return true;
}

const JsonValue& ChildOf(const JsonValue& object, const char* name) {
    static const JsonValue nullValue;
    const JsonValue* member = object.Find(String(name));
    if (member == nullptr) {
        return nullValue;
    }
    return *member;
}

String TextOrNumber(const JsonValue& value) {
    if (value.IsText()) {
        return value.AsText();
    }
    if (value.IsInteger()) {
        return String::FromInteger(value.AsInteger());
    }
    return String();
}

void AppendTexts(const JsonValue& array, Array<String>& target) {
    if (!array.IsArray()) {
        return;
    }
    for (size_t i = 0; i < array.Count(); ++i) {
        const JsonValue& item = array.ItemAt(i);
        if (item.IsText()) {
            target.Push(item.AsText());
        }
    }
}

void AppendNames(const JsonValue& array, Array<String>& target) {
    if (!array.IsArray()) {
        return;
    }
    for (size_t i = 0; i < array.Count(); ++i) {
        const JsonValue& item = array.ItemAt(i);
        if (!item.IsObject()) {
            continue;
        }
        const String name = ChildOf(item, "name").AsText();
        if (!name.IsEmpty()) {
            target.Push(name);
        }
    }
}

bool LoadModuleOptions(ProjectModule& projectModule, String& problem) {
    const String moduleFile = JoinPath(projectModule.path, String("src\\main\\module.json5"));
    const WideString native(ExtendedPath(moduleFile));
    const DWORD attributes = GetFileAttributesW(native.Data());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const DWORD error = GetLastError();
        // Some legacy projects have no module.json5. Never treat an unreadable
        // or redirected descriptor as a legacy module with an unknown type.
        if ((error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) && SamePath(ResolveRealPath(moduleFile), moduleFile)) {
            return true;
        }
        problem = String("Cannot inspect ") + moduleFile + ": " + DescribeSystemError(error);
        return false;
    }
    if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
        problem = String("Expected a regular module descriptor: ") + moduleFile;
        return false;
    }
    JsonValue moduleRoot;
    if (!ReadProjectFile(moduleFile, moduleRoot, problem)) {
        return false;
    }
    const JsonValue& moduleBlock = ChildOf(moduleRoot, "module");
    projectModule.type = ChildOf(moduleBlock, "type").AsText();
    if (projectModule.type != "entry" && projectModule.type != "feature" &&
        projectModule.type != "shared" && projectModule.type != "har") {
        problem = String("Missing or invalid module.type in ") + moduleFile;
        return false;
    }
    if (moduleBlock.Find("deliveryWithInstall") != nullptr && moduleBlock.Find("deliveryWithInstall")->Kind() != JsonKind::Boolean) {
        problem = String("Invalid module.deliveryWithInstall in ") + moduleFile;
        return false;
    }
    projectModule.deliveryWithInstall = moduleBlock.GetBoolean("deliveryWithInstall");
    projectModule.mainAbility = ChildOf(moduleBlock, "mainElement").AsText();
    AppendTexts(ChildOf(moduleBlock, "deviceTypes"), projectModule.deviceTypes);
    AppendNames(ChildOf(moduleBlock, "abilities"), projectModule.abilities);
    AppendNames(ChildOf(moduleBlock, "requestPermissions"), projectModule.permissions);
    return true;
}

bool LoadModuleBuildOptions(ProjectModule& projectModule, String& problem) {
    const String buildFile = JoinPath(projectModule.path, String("build-profile.json5"));
    if (!FileExists(buildFile)) {
        return true;
    }
    JsonValue buildRoot;
    if (!ReadProjectFile(buildFile, buildRoot, problem)) {
        return false;
    }
    const JsonValue& nativeOptions = ChildOf(ChildOf(buildRoot, "buildOption"), "externalNativeOptions");
    if (nativeOptions.IsObject()) {
        projectModule.hasNativeCode = true;
        AppendTexts(ChildOf(nativeOptions, "abiFilters"), projectModule.nativeArchitectures);
    }
    return true;
}

// A missing output tree is normal before a first build. A failed enumeration
// cannot be treated as an empty baseline for detecting newly produced packages.
bool CollectArtifacts(const String& root, const String& directory, const String& moduleName, const String& target,
                      bool nestedHar, Array<BuildArtifact>& artifacts, String& problem) {
    if (NormalizePath(directory) != directory || !IsPathInside(directory, root) || !SamePath(ResolveRealPath(directory), directory)) {
        problem = String("Cannot verify the build output directory: ") + directory;
        return false;
    }
    String current = directory;
    for (;;) {
        const WideString native(ExtendedPath(current));
        const DWORD attributes = GetFileAttributesW(native.Data());
        if (attributes != INVALID_FILE_ATTRIBUTES) {
            if ((attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != FILE_ATTRIBUTE_DIRECTORY) {
                problem = String("Expected a regular build directory: ") + current;
                return false;
            }
            if (current != directory) {
                return true;
            }
            break;
        }
        const DWORD error = GetLastError();
        if ((error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) || SamePath(current, root)) {
            problem = String("Cannot inspect ") + current + ": " + DescribeSystemError(error);
            return false;
        }
        current = ParentOf(current);
    }
    Array<DirectoryEntry> entries;
    uint32_t systemError = 0;
    if (!ListDirectory(directory, entries, systemError)) {
        problem = String("Cannot list ") + directory + ": " + DescribeSystemError(systemError);
        return false;
    }
    for (size_t i = 0; i < entries.Count(); ++i) {
        const DirectoryEntry& entry = entries[i];
        if (entry.isDirectory) {
            continue;
        }
        const String extension = ExtensionOf(entry.name).ToLower();
        const String kind = extension.Substring(1);
        const bool moduleOutput = kind == "har" || (!nestedHar && (kind == "hap" || kind == "hsp"));
        if (moduleName.IsEmpty() ? kind != "app" : !moduleOutput) {
            continue;
        }
        BuildArtifact artifact;
        artifact.path = JoinPath(directory, entry.name);
        if (entry.isLink || !InspectArtifact(artifact, problem)) {
            problem = String("Cannot verify the build output file: ") + artifact.path;
            return false;
        }
        artifact.kind = kind;
        artifact.module = moduleName;
        artifact.target = target;
        const String lowerName = entry.name.ToLower();
        artifact.isSigned = lowerName.EndsWith(String("-signed") + extension);
        artifacts.Push(Move(artifact));
    }
    return true;
}

bool IsPlainDirectoryName(const String& name) {
    if (name.IsEmpty() || name != name.Trim() || name.EndsWith(".")) {
        return false;
    }
    if (name.IndexOf(String("\\")) != String::notFound || name.IndexOf(String("/")) != String::notFound
        || name.IndexOf(String(":")) != String::notFound) {
        return false;
    }
    return true;
}

bool LoadTargets(const JsonValue& item, ProjectModule& module, String& problem) {
    const JsonValue* targets = item.Find("targets");
    if (targets == nullptr) {
        return true;
    }
    if (!targets->IsArray()) {
        problem = String("Expected an array of targets for module ") + module.name;
        return false;
    }
    for (size_t i = 0; i < targets->Count(); ++i) {
        const JsonValue& target = targets->ItemAt(i);
        const String name = target.GetText("name");
        if (!IsPlainDirectoryName(name)) {
            problem = String("Invalid target name for module ") + module.name;
            return false;
        }
        for (const String& previous : module.targets) {
            if (previous == name) {
                problem = String("Duplicate target name for module ") + module.name + ": " + name;
                return false;
            }
        }
        module.targets.Push(name);
        const JsonValue* products = target.Find("applyToProducts");
        if (products == nullptr) {
            continue;
        }
        TargetProducts mapping;
        mapping.target = name;
        AppendTexts(*products, mapping.products);
        if (!products->IsArray() || products->Count() != mapping.products.Count()) {
            problem = String("Invalid applyToProducts for module ") + module.name;
            return false;
        }
        for (const String& product : mapping.products) {
            if (!IsPlainDirectoryName(product)) {
                problem = String("Invalid product name for module ") + module.name;
                return false;
            }
        }
        module.targetProducts.Push(Move(mapping));
    }
    return true;
}

// Sorts signed files before others, keeping the order within each group.
void SortSignedFirst(Array<BuildArtifact>& artifacts, size_t start, size_t end) {
    if (start >= end) {
        return;
    }
    Array<BuildArtifact> sorted;
    sorted.Reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        if (artifacts[i].isSigned) {
            sorted.Push(Move(artifacts[i]));
        }
    }
    for (size_t i = start; i < end; ++i) {
        if (!artifacts[i].isSigned) {
            sorted.Push(Move(artifacts[i]));
        }
    }
    for (size_t i = start; i < end; ++i) {
        artifacts[i] = Move(sorted[i - start]);
    }
}

void PushJsonText(JsonValue& object, const char* name, const String& value) {
    if (!value.IsEmpty()) {
        object.SetText(String(name), value);
    }
}

JsonValue TextsToJson(const Array<String>& texts) {
    JsonValue result = JsonValue::NewArray();
    for (size_t i = 0; i < texts.Count(); ++i) {
        result.Push(JsonValue::FromText(texts[i]));
    }
    return result;
}

}  // namespace

bool LoadProject(const String& directory, ProjectModel& project, String& problem) {
    project = ProjectModel();
    problem.Clear();
    project.directory = NormalizePath(directory);
    if (project.directory.IsEmpty() || !SamePath(ResolveRealPath(project.directory), project.directory)) {
        problem = String("The project directory was redirected or could not be verified: ") + directory;
        return false;
    }
    const String profilePath = JoinPath(project.directory, String("build-profile.json5"));
    if (!FileExists(profilePath)) {
        problem = String("No HarmonyOS project was found in ") + directory
            + String(": build-profile.json5 is missing.");
        return false;
    }
    JsonValue root;
    if (!ReadProjectFile(profilePath, root, problem)) {
        return false;
    }
    const JsonValue& app = ChildOf(root, "app");
    const JsonValue& modules = ChildOf(root, "modules");
    if (!modules.IsArray()) {
        problem = profilePath + String(" has no list of modules; choose the project directory, not a module directory.");
        return false;
    }
    AppendNames(ChildOf(app, "signingConfigs"), project.signingConfigs);
    const JsonValue& products = ChildOf(app, "products");
    if (products.IsArray()) {
        for (size_t i = 0; i < products.Count(); ++i) {
            const JsonValue& item = products.ItemAt(i);
            if (!item.IsObject()) {
                continue;
            }
            ProjectProduct product;
            product.name = ChildOf(item, "name").AsText();
            if (item.Find("bundleName") != nullptr) {
                product.bundleName = item.GetText("bundleName");
                if (product.bundleName.Trim().IsEmpty()) {
                    problem = String("Invalid bundle name in product ") + product.name;
                    return false;
                }
            }
            for (const auto& previous : project.products) {
                if (previous.name == product.name) {
                    problem = String("Duplicate product name in build-profile.json5: ") + product.name;
                    return false;
                }
            }
            product.signingConfig = ChildOf(item, "signingConfig").AsText();
            product.compatibleSdkVersion = TextOrNumber(ChildOf(item, "compatibleSdkVersion"));
            product.targetSdkVersion = TextOrNumber(ChildOf(item, "targetSdkVersion"));
            product.runtimeSystem = ChildOf(item, "runtimeOS").AsText();
            project.products.Push(Move(product));
        }
    }

    const String appFile = JoinPath(project.directory, String("AppScope\\app.json5"));
    if (FileExists(appFile)) {
        JsonValue appRoot;
        if (!ReadProjectFile(appFile, appRoot, problem)) {
            return false;
        }
        const JsonValue& appBlock = ChildOf(appRoot, "app");
        project.bundleName = ChildOf(appBlock, "bundleName").AsText();
        project.versionName = ChildOf(appBlock, "versionName").AsText();
        const JsonValue& versionCode = ChildOf(appBlock, "versionCode");
        if (versionCode.IsInteger()) {
            project.versionCode = versionCode.AsInteger();
        }
    }

    const String hvigorFile = JoinPath(project.directory, String("hvigor\\hvigor-config.json5"));
    if (FileExists(hvigorFile)) {
        JsonValue hvigorRoot;
        if (!ReadProjectFile(hvigorFile, hvigorRoot, problem)) {
            return false;
        }
        project.modelVersion = ChildOf(hvigorRoot, "modelVersion").AsText();
    }

    for (size_t i = 0; i < modules.Count(); ++i) {
        const JsonValue& item = modules.ItemAt(i);
        const String name = ChildOf(item, "name").AsText();
        const String sourcePath = ChildOf(item, "srcPath").AsText();
        if (!item.IsObject() || name.Trim().IsEmpty() || sourcePath.Trim().IsEmpty()) {
            problem = String::Format("Invalid modules[%zu] in build-profile.json5: expected a non-empty name and srcPath.", i);
            return false;
        }
        if (FindModule(project, name) != nullptr) {
            problem = String("Duplicate module name in build-profile.json5: ") + name;
            return false;
        }
        ProjectModule projectModule;
        projectModule.name = name;
        projectModule.path = NormalizePath(IsAbsolutePath(sourcePath) ? sourcePath : JoinPath(project.directory, sourcePath));
        if (projectModule.path.IsEmpty() || !IsPathInside(projectModule.path, project.directory)) {
            problem = String("The module ") + name + String(" is outside of the project directory.");
            return false;
        }
        // Missing declared modules are reported by i18n_check. A redirected module must
        // never be opened, even when its destination is another configured project.
        const String realModule = ResolveRealPath(projectModule.path);
        if (!IsPathInside(realModule, project.directory) || !SamePath(realModule, projectModule.path)) {
            problem = String("The module ") + name + " was redirected or is outside of the project directory.";
            return false;
        }
        projectModule.path = realModule;
        if (!LoadTargets(item, projectModule, problem) || !LoadModuleOptions(projectModule, problem) ||
            !LoadModuleBuildOptions(projectModule, problem)) {
            return false;
        }
        project.modules.Push(Move(projectModule));
    }
    return true;
}

const ProjectModule* FindModule(const ProjectModel& project, const String& name) noexcept {
    for (size_t i = 0; i < project.modules.Count(); ++i) {
        if (project.modules[i].name == name) {
            return &project.modules[i];
        }
    }
    return nullptr;
}

String ProductBundleName(const ProjectModel& project, const String& productName) {
    const String wanted = productName.IsEmpty() ? String("default") : productName;
    for (const auto& product : project.products) {
        if (product.name == wanted) {
            return product.bundleName.IsEmpty() ? project.bundleName : product.bundleName;
        }
    }
    return project.products.IsEmpty() ? project.bundleName : String();
}

bool TargetsProduct(const ProjectModule& module, const String& target, const String& product) {
    if (module.type == "har" || target == "ohosTest") {
        return true;
    }
    const String wanted = product.IsEmpty() ? String("default") : product;
    for (const TargetProducts& mapping : module.targetProducts) {
        if (mapping.target == target) {
            for (const String& name : mapping.products) {
                if (name == wanted) {
                    return true;
                }
            }
            return false;
        }
    }
    // Hvigor's ordinary HAP targets default to applyToProducts: ["default"].
    // Projects with no declared targets keep their implicit target.
    return module.targets.IsEmpty() || wanted == "default";
}

bool InspectArtifact(BuildArtifact& artifact, String& problem, void** retained) {
    if (retained != nullptr) {
        *retained = nullptr;
    }
    const String& path = artifact.path;
    const WideString native(ExtendedPath(path));
    const DWORD access = retained == nullptr ? FILE_READ_ATTRIBUTES : GENERIC_READ;
    const DWORD share = retained == nullptr ? FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE : FILE_SHARE_READ;
    const HANDLE file = CreateFileW(native.Data(), access, share, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        problem = String("Cannot open the selected package: ") + path;
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info = {};
    FILE_BASIC_INFO times = {};
    const WideString expected(path.StartsWith("\\\\") ? String("\\\\?\\UNC\\") + path.Substring(2) : String("\\\\?\\") + path);
    Array<wchar_t> actual;
    actual.Reserve(expected.Length() + 1);
    const DWORD length = GetFinalPathNameByHandleW(file, actual.Data(), static_cast<DWORD>(expected.Length() + 1),
                                                  FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length == 0 || length != expected.Length() || CompareStringOrdinal(actual.Data(), -1, expected.Data(), -1, TRUE) != CSTR_EQUAL ||
        !GetFileInformationByHandle(file, &info) || !GetFileInformationByHandleEx(file, FileBasicInfo, &times, sizeof(times)) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        (retained != nullptr && info.nNumberOfLinks != 1)) {
        CloseHandle(file);
        problem = String("Cannot verify the selected package: ") + path;
        return false;
    }
    artifact.volumeSerial = info.dwVolumeSerialNumber;
    artifact.fileIndex = (static_cast<uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    artifact.changeTime = static_cast<uint64_t>(times.ChangeTime.QuadPart);
    artifact.modifiedTime = static_cast<uint64_t>(times.LastWriteTime.QuadPart);
    artifact.byteCount = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (retained == nullptr) {
        CloseHandle(file);
    } else {
        *retained = file;
    }
    return true;
}

bool SameArtifact(const BuildArtifact& first, const BuildArtifact& second) {
    return first.volumeSerial == second.volumeSerial && first.fileIndex == second.fileIndex &&
        first.changeTime == second.changeTime && first.modifiedTime == second.modifiedTime &&
        first.byteCount == second.byteCount && SamePath(first.path, second.path);
}

bool FindBuildArtifacts(const ProjectModel& project, const String& productName, Array<BuildArtifact>& artifacts, String& problem) {
    artifacts.Clear();
    problem.Clear();
    const String product = productName.IsEmpty() ? String("default") : productName;
    if (!IsPlainDirectoryName(product)) {
        problem = String("Invalid product directory name: ") + product;
        return false;
    }
    Array<BuildArtifact> found;
    for (size_t i = 0; i < project.modules.Count(); ++i) {
        const ProjectModule& projectModule = project.modules[i];
        Array<String> targetNames;
        if (projectModule.targets.IsEmpty()) {
            targetNames.Push(String("default"));
        } else {
            for (size_t j = 0; j < projectModule.targets.Count(); ++j) {
                targetNames.Push(projectModule.targets[j]);
            }
        }
        for (size_t j = 0; j < targetNames.Count(); ++j) {
            const String& target = targetNames[j];
            if (!IsPlainDirectoryName(target)) {
                problem = String("Invalid target directory name: ") + target;
                return false;
            }
            if (target != "ohosTest" && !TargetsProduct(projectModule, target, product)) {
                continue;
            }
            const size_t moduleStart = found.Count();
            const String outputDirectory = JoinPath(
                JoinPath(JoinPath(JoinPath(projectModule.path, String("build")), product), String("outputs")),
                targetNames[j]);
            if (!CollectArtifacts(project.directory, outputDirectory, projectModule.name, target, false, found, problem) ||
                !CollectArtifacts(project.directory, JoinPath(outputDirectory, "outputs"), projectModule.name, target, true, found, problem)) {
                return false;
            }
            SortSignedFirst(found, moduleStart, found.Count());
        }
    }
    const String appDirectory = JoinPath(JoinPath(JoinPath(project.directory, String("build")), String("outputs")), product);
    const size_t appStart = found.Count();
    if (!CollectArtifacts(project.directory, appDirectory, String(), String(), false, found, problem)) {
        return false;
    }
    SortSignedFirst(found, appStart, found.Count());
    artifacts = Move(found);
    return true;
}

Array<BuildArtifact> FindBuildArtifacts(const ProjectModel& project, const String& productName) {
    Array<BuildArtifact> artifacts;
    String problem;
    (void)FindBuildArtifacts(project, productName, artifacts, problem);
    return artifacts;
}

JsonValue ProjectToJson(const ProjectModel& project) {
    JsonValue result = JsonValue::NewObject();
    result.SetText(String("directory"), project.directory);
    PushJsonText(result, "bundleName", project.bundleName);
    PushJsonText(result, "versionName", project.versionName);
    if (project.versionCode > 0) {
        result.SetInteger(String("versionCode"), project.versionCode);
    }
    PushJsonText(result, "modelVersion", project.modelVersion);
    result.Set(String("signingConfigs"), TextsToJson(project.signingConfigs));
    JsonValue products = JsonValue::NewArray();
    for (size_t i = 0; i < project.products.Count(); ++i) {
        const ProjectProduct& product = project.products[i];
        JsonValue item = JsonValue::NewObject();
        item.SetText(String("name"), product.name);
        PushJsonText(item, "bundleName", product.bundleName);
        PushJsonText(item, "signingConfig", product.signingConfig);
        PushJsonText(item, "compatibleSdkVersion", product.compatibleSdkVersion);
        PushJsonText(item, "targetSdkVersion", product.targetSdkVersion);
        PushJsonText(item, "runtimeOS", product.runtimeSystem);
        products.Push(Move(item));
    }
    result.Set(String("products"), Move(products));
    JsonValue moduleList = JsonValue::NewArray();
    for (size_t i = 0; i < project.modules.Count(); ++i) {
        const ProjectModule& projectModule = project.modules[i];
        JsonValue item = JsonValue::NewObject();
        item.SetText(String("name"), projectModule.name);
        item.SetText(String("path"), projectModule.path);
        item.SetText(String("type"), projectModule.type);
        PushJsonText(item, "mainAbility", projectModule.mainAbility);
        item.Set(String("deviceTypes"), TextsToJson(projectModule.deviceTypes));
        item.Set(String("abilities"), TextsToJson(projectModule.abilities));
        item.Set(String("targets"), TextsToJson(projectModule.targets));
        item.Set(String("permissions"), TextsToJson(projectModule.permissions));
        if (projectModule.hasNativeCode) {
            item.Set(String("nativeArchitectures"), TextsToJson(projectModule.nativeArchitectures));
        }
        moduleList.Push(Move(item));
    }
    result.Set(String("modules"), Move(moduleList));
    return result;
}

}  // namespace HarmonyMcp
