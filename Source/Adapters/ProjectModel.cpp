#include "Adapters/ProjectModel.h"

#include "Core/FileSystem.h"
#include "Core/Json5.h"
#include "Core/Path.h"
#include "Core/Process.h"

namespace HarmonyMcp {

namespace {

constexpr size_t maximumProjectFileBytes = 4 * 1024 * 1024;

bool ReadProjectFile(const String& path, JsonValue& value, String& problem) {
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
    if (!FileExists(moduleFile)) {
        return true;
    }
    JsonValue moduleRoot;
    if (!ReadProjectFile(moduleFile, moduleRoot, problem)) {
        return false;
    }
    const JsonValue& moduleBlock = ChildOf(moduleRoot, "module");
    projectModule.type = ChildOf(moduleBlock, "type").AsText();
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

// Collects artifacts of one kind, in the order the directory lists them.
void CollectArtifacts(
    const String& directory,
    const String& kind,
    const String& moduleName,
    Array<BuildArtifact>& artifacts) {
    if (!DirectoryExists(directory)) {
        return;
    }
    Array<DirectoryEntry> entries;
    uint32_t systemError = 0;
    if (!ListDirectory(directory, entries, systemError)) {
        return;
    }
    const String wantedExtension = String(".") + kind;
    for (size_t i = 0; i < entries.Count(); ++i) {
        const DirectoryEntry& entry = entries[i];
        if (entry.isDirectory) {
            continue;
        }
        const String extension = ExtensionOf(entry.name).ToLower();
        if (extension != wantedExtension) {
            continue;
        }
        BuildArtifact artifact;
        artifact.path = JoinPath(directory, entry.name);
        artifact.kind = kind;
        artifact.module = moduleName;
        artifact.byteCount = entry.byteCount;
        artifact.modifiedTime = entry.modifiedTime;
        const String lowerName = entry.name.ToLower();
        artifact.isSigned = lowerName.EndsWith(String("-signed") + extension);
        artifacts.Push(Move(artifact));
    }
}

bool IsPlainDirectoryName(const String& name) {
    if (name.IsEmpty() || name == String(".") || name == String("..")) {
        return false;
    }
    if (name.IndexOf(String("\\")) != String::notFound || name.IndexOf(String("/")) != String::notFound
        || name.IndexOf(String(":")) != String::notFound) {
        return false;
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
    AppendNames(ChildOf(root, "signingConfigs"), project.signingConfigs);
    const JsonValue& products = ChildOf(app, "products");
    if (products.IsArray()) {
        for (size_t i = 0; i < products.Count(); ++i) {
            const JsonValue& item = products.ItemAt(i);
            if (!item.IsObject()) {
                continue;
            }
            ProjectProduct product;
            product.name = ChildOf(item, "name").AsText();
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
        if (!item.IsObject()) {
            continue;
        }
        const String name = ChildOf(item, "name").AsText();
        const String sourcePath = ChildOf(item, "srcPath").AsText();
        if (name.IsEmpty() || sourcePath.IsEmpty()) {
            continue;
        }
        ProjectModule projectModule;
        projectModule.name = name;
        projectModule.path = NormalizePath(IsAbsolutePath(sourcePath) ? sourcePath : JoinPath(project.directory, sourcePath));
        if (projectModule.path.IsEmpty() || !IsPathInside(projectModule.path, project.directory)) {
            problem = String("The module ") + name + String(" is outside of the project directory.");
            return false;
        }
        AppendNames(ChildOf(item, "targets"), projectModule.targets);
        if (!LoadModuleOptions(projectModule, problem) || !LoadModuleBuildOptions(projectModule, problem)) {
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

Array<BuildArtifact> FindBuildArtifacts(const ProjectModel& project, const String& productName) {
    const String product = productName.IsEmpty() ? String("default") : productName;
    if (!IsPlainDirectoryName(product)) {
        return Array<BuildArtifact>();
    }
    Array<BuildArtifact> artifacts;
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
            if (!IsPlainDirectoryName(targetNames[j])) {
                continue;
            }
            const size_t moduleStart = artifacts.Count();
            const String outputDirectory = JoinPath(
                JoinPath(JoinPath(JoinPath(projectModule.path, String("build")), product), String("outputs")),
                targetNames[j]);
            CollectArtifacts(outputDirectory, String("hap"), projectModule.name, artifacts);
            CollectArtifacts(outputDirectory, String("hsp"), projectModule.name, artifacts);
            CollectArtifacts(outputDirectory, String("har"), projectModule.name, artifacts);
            CollectArtifacts(JoinPath(outputDirectory, String("outputs")), String("har"), projectModule.name, artifacts);
            SortSignedFirst(artifacts, moduleStart, artifacts.Count());
        }
    }
    const String appDirectory = JoinPath(JoinPath(JoinPath(project.directory, String("build")), String("outputs")), product);
    const size_t appStart = artifacts.Count();
    CollectArtifacts(appDirectory, String("app"), String(), artifacts);
    SortSignedFirst(artifacts, appStart, artifacts.Count());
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
