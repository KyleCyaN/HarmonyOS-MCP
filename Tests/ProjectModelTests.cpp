#include "TestFramework.h"

#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"

namespace HarmonyMcp {

namespace {

String ProjectScratch(const char* name) {
    return JoinPath(NormalizePath(String("ProjectModelScratch")), String(name));
}

bool WriteProjectFile(const String& directory, const char* relative, const char* content) {
    const String path = JoinPath(directory, String(relative));
    uint32_t systemError = 0;
    if (!CreateDirectories(ParentOf(path), systemError)) {
        return false;
    }
    return WriteWholeFile(path, String(content), systemError);
}

// Writes the sample project used by the other tests below directory.
bool WriteSampleProject(const String& directory) {
    const char* profile = R"json({
        // project level configuration
        "app": {
            "signingConfigs": [],
            "products": [
                {
                    "name": "default",
                    "compatibleSdkVersion": "5.0.5(17)",
                    "runtimeOS": "HarmonyOS",
                }
            ]
        },
        "modules": [
            { "name": "entry", "srcPath": "./entry", "targets": [ { "name": "default" } ] },
            { "name": "library", "srcPath": "./library", "targets": [ { "name": "default" } ] },
        ]
    })json";
    const char* app = R"json({
        "app": {
            "bundleName": "com.example.sample",
            "versionCode": 1000000,
            "versionName": "1.0.0"
        }
    })json";
    const char* hvigor = R"json({
        "modelVersion": "5.0.5"
    })json";
    const char* moduleInfo = R"json({
        "module": {
            "name": "entry",
            "type": "entry",
            "mainElement": "EntryAbility",
            "deviceTypes": ["phone", "2in1"],
            "abilities": [ { "name": "EntryAbility" } ],
            "requestPermissions": [
                { "name": "ohos.permission.INTERNET" }
            ]
        }
    })json";
    const char* entryBuild = R"json({
        "buildOption": {
            "externalNativeOptions": {
                "abiFilters": ["arm64-v8a", "x86_64"]
            }
        }
    })json";
    return WriteProjectFile(directory, "build-profile.json5", profile)
        && WriteProjectFile(directory, "AppScope/app.json5", app)
        && WriteProjectFile(directory, "hvigor/hvigor-config.json5", hvigor)
        && WriteProjectFile(directory, "entry/src/main/module.json5", moduleInfo)
        && WriteProjectFile(directory, "entry/build-profile.json5", entryBuild);
}

}  // namespace

TEST_CASE(ProjectLoad) {
    const String directory = ProjectScratch("Load");
    REQUIRE(WriteSampleProject(directory));

    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    CHECK_TEXT(project.directory.Data(), NormalizePath(directory).Data());
    CHECK_TEXT(project.bundleName.Data(), "com.example.sample");
    CHECK_TEXT(project.versionName.Data(), "1.0.0");
    CHECK_INTEGER(project.versionCode, 1000000);
    CHECK_TEXT(project.modelVersion.Data(), "5.0.5");
    CHECK_INTEGER(project.signingConfigs.Count(), 0);
    REQUIRE(project.products.Count() == 1);
    CHECK_TEXT(project.products[0].name.Data(), "default");
    CHECK_TEXT(project.products[0].compatibleSdkVersion.Data(), "5.0.5(17)");
    CHECK_TEXT(project.products[0].runtimeSystem.Data(), "HarmonyOS");
    CHECK(project.products[0].signingConfig.IsEmpty());
    REQUIRE(project.modules.Count() == 2);
    CHECK_TEXT(project.modules[0].name.Data(), "entry");
    CHECK_TEXT(project.modules[0].type.Data(), "entry");
    CHECK_TEXT(project.modules[0].mainAbility.Data(), "EntryAbility");
    CHECK_INTEGER(project.modules[0].deviceTypes.Count(), 2);
    CHECK_TEXT(project.modules[0].deviceTypes[0].Data(), "phone");
    CHECK_TEXT(project.modules[0].deviceTypes[1].Data(), "2in1");
    CHECK_INTEGER(project.modules[0].abilities.Count(), 1);
    CHECK_TEXT(project.modules[0].abilities[0].Data(), "EntryAbility");
    CHECK_INTEGER(project.modules[0].permissions.Count(), 1);
    CHECK_TEXT(project.modules[0].permissions[0].Data(), "ohos.permission.INTERNET");
    CHECK_INTEGER(project.modules[0].targets.Count(), 1);
    CHECK_TEXT(project.modules[0].targets[0].Data(), "default");
    CHECK_INTEGER(project.modules[0].nativeArchitectures.Count(), 2);
    CHECK_TEXT(project.modules[0].nativeArchitectures[0].Data(), "arm64-v8a");
    CHECK_TEXT(project.modules[0].nativeArchitectures[1].Data(), "x86_64");
    CHECK_TEXT(project.modules[1].name.Data(), "library");
    CHECK_TEXT(project.modules[1].type.Data(), "");
    CHECK(project.modules[1].path.EndsWith(String("\\library")));
    CHECK(!project.modules[1].hasNativeCode);
    CHECK(FindModule(project, String("none")) == nullptr);
    CHECK(FindModule(project, String("entry")) != nullptr);
    const ProjectModule* entry = FindModule(project, String("entry"));
    REQUIRE(entry != nullptr);
    CHECK(entry->hasNativeCode);
}

TEST_CASE(ProjectMissing) {
    const String empty = ProjectScratch("Missing");
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(empty, systemError));
    ProjectModel project;
    String problem;
    CHECK(!LoadProject(empty, project, problem));
    CHECK(problem.StartsWith(String("No HarmonyOS project was found in")));

    const String wrongDirectory = ProjectScratch("MissingWrong");
    REQUIRE(WriteProjectFile(wrongDirectory, "build-profile.json5", R"json({"apiType":"stageMode"})json"));
    CHECK(!LoadProject(wrongDirectory, project, problem));
    CHECK(problem.Contains(String("has no list of modules")));
}

TEST_CASE(ProjectInvalidFile) {
    const String directory = ProjectScratch("InvalidFile");
    REQUIRE(WriteSampleProject(directory));
    REQUIRE(WriteProjectFile(directory, "AppScope/app.json5", "{"));
    ProjectModel project;
    String problem;
    CHECK(!LoadProject(directory, project, problem));
    CHECK(problem.Contains(String("is not valid JSON5")));

    const String moduleDirectory = ProjectScratch("InvalidModule");
    REQUIRE(WriteSampleProject(moduleDirectory));
    REQUIRE(WriteProjectFile(moduleDirectory, "entry/src/main/module.json5", "{"));
    CHECK(!LoadProject(moduleDirectory, project, problem));
    CHECK(problem.Contains(String("module.json5 is not valid JSON5")));
}

TEST_CASE(ProjectModuleOutside) {
    const String directory = ProjectScratch("Outside");
    const char* profile = R"json({
        "app": { "products": [] },
        "modules": [
            { "name": "entry", "srcPath": "../other" }
        ]
    })json";
    REQUIRE(WriteProjectFile(directory, "build-profile.json5", profile));
    ProjectModel project;
    String problem;
    CHECK(!LoadProject(directory, project, problem));
    CHECK_TEXT(problem.Data(), "The module entry is outside of the project directory.");
}

TEST_CASE(ProjectArtifacts) {
    const String directory = ProjectScratch("Artifacts");
    REQUIRE(WriteSampleProject(directory));
    REQUIRE(WriteProjectFile(
        directory,
        "entry/build/default/outputs/default/entry-default-unsigned.hap",
        "hap"));
    REQUIRE(WriteProjectFile(
        directory,
        "entry/build/default/outputs/default/entry-default-signed.hap",
        "hap"));
    REQUIRE(WriteProjectFile(
        directory,
        "build/outputs/default/sample-default-unsigned.app",
        "app"));

    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    const Array<BuildArtifact> artifacts = FindBuildArtifacts(project, String());
    REQUIRE(artifacts.Count() == 3);
    CHECK(artifacts[0].isSigned);
    CHECK_TEXT(artifacts[0].kind.Data(), "hap");
    CHECK_TEXT(artifacts[0].module.Data(), "entry");
    CHECK_TEXT(artifacts[2].kind.Data(), "app");
    CHECK(artifacts[2].module.IsEmpty());
    CHECK_INTEGER(FindBuildArtifacts(project, String("..")).Count(), 0);
}

TEST_CASE(ProjectJson) {
    const String directory = ProjectScratch("Json");
    REQUIRE(WriteSampleProject(directory));
    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    const JsonValue json = ProjectToJson(project);
    const JsonValue* moduleList = json.Find(String("modules"));
    REQUIRE(moduleList != nullptr);
    CHECK_INTEGER(moduleList->Count(), 2);
    const String serialized = json.Serialize();
    const String expected = String("\"nativeArchitectures\":[\"arm64-v8a\",\"x86_64\"]");
    const size_t first = serialized.IndexOf(expected);
    REQUIRE(first != String::notFound);
    CHECK(serialized.IndexOf(expected, first + 1) == String::notFound);
}

}  // namespace HarmonyMcp
