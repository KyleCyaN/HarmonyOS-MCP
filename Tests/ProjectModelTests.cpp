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

TEST_CASE(ProjectReadsAppSigningNamesWithoutMaterial) {
    const String directory = ProjectScratch("Signing");
    const char* profile = R"json({
        "app": {
            "signingConfigs": [{"name":"local","material":{"keyAlias":"private-alias"}}],
            "products": [{"name":"default","signingConfig":"local"}]
        },
        "modules":[]
    })json";
    REQUIRE(WriteProjectFile(directory, "build-profile.json5", profile));
    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    REQUIRE(project.signingConfigs.Count() == 1);
    REQUIRE(project.products.Count() == 1);
    CHECK_TEXT(project.signingConfigs[0].Data(), "local");
    CHECK(project.signingConfigs[0] == project.products[0].signingConfig);
    const JsonValue json = ProjectToJson(project);
    const JsonValue* names = json.Find("signingConfigs");
    REQUIRE(names != nullptr);
    CHECK_TEXT(names->ItemAt(0).AsText().Data(), "local");
    CHECK(!json.Serialize().Contains("private-alias"));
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

TEST_CASE(ProjectProductBundleOverridesIncludeDefault) {
    const String directory = ProjectScratch("ProductBundles");
    REQUIRE(WriteSampleProject(directory));
    REQUIRE(WriteProjectFile(directory, "build-profile.json5", R"({
        "app":{"products":[{"name":"default","bundleName":"com.example.beta"},
                           {"name":"qa","bundleName":"com.example.qa"},{"name":"production"}]},
        "modules":[]
    })"));
    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    CHECK_TEXT(ProductBundleName(project, "").Data(), "com.example.beta");
    CHECK_TEXT(ProductBundleName(project, "default").Data(), "com.example.beta");
    CHECK_TEXT(ProductBundleName(project, "qa").Data(), "com.example.qa");
    CHECK_TEXT(ProductBundleName(project, "production").Data(), "com.example.sample");
    CHECK(ProductBundleName(project, "missing").IsEmpty());
    const JsonValue info = ProjectToJson(project);
    REQUIRE(info.Find("products") != nullptr);
    CHECK_TEXT(info.Find("products")->ItemAt(1).GetText("bundleName").Data(), "com.example.qa");
    REQUIRE(WriteProjectFile(directory, "build-profile.json5",
        R"({"app":{"products":[{"name":"default","bundleName":null}]},"modules":[]})"));
    CHECK(!LoadProject(directory, project, problem));
}

TEST_CASE(ProjectRejectsExistingDescriptorWithoutValidModuleType) {
    const String directory = ProjectScratch("InvalidModuleType");
    REQUIRE(WriteSampleProject(directory));
    const char* const invalid[] = {
        "{}", R"({"module":{}})", R"({"module":{"type":"unknown"}})", R"({"module":{"type":12}})",
        R"({"module":{"type":"feature","deliveryWithInstall":"true"}})"
    };
    for (const char* descriptor : invalid) {
        REQUIRE(WriteProjectFile(directory, "entry/src/main/module.json5", descriptor));
        ProjectModel project;
        String problem;
        CHECK(!LoadProject(directory, project, problem));
        CHECK(problem.Contains("module."));
    }
    ProjectModel project;
    String problem;
    REQUIRE(WriteSampleProject(directory));
    REQUIRE(LoadProject(directory, project, problem));
    REQUIRE(project.modules.Count() == 2);
    CHECK(project.modules[1].type.IsEmpty());
}

TEST_CASE(ProjectDefaultMappingsAndHarProducts) {
    const String directory = ProjectScratch("DefaultAndHarMappings");
    REQUIRE(WriteProjectFile(directory, "build-profile.json5", R"({
        "modules":[
            {"name":"feature","srcPath":"feature","targets":[{"name":"default"}]},
            {"name":"library","srcPath":"library","targets":[{"name":"default","applyToProducts":["default"]}]}
        ]
    })"));
    REQUIRE(WriteProjectFile(directory, "feature/src/main/module.json5", R"({"module":{"type":"feature","deliveryWithInstall":true}})"));
    REQUIRE(WriteProjectFile(directory, "library/src/main/module.json5", R"({"module":{"type":"har"}})"));
    REQUIRE(WriteProjectFile(directory, "feature/build/qa/outputs/default/feature.hap", "old"));
    REQUIRE(WriteProjectFile(directory, "library/build/qa/outputs/default/library.har", "qa"));
    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    REQUIRE(project.modules.Count() == 2);
    CHECK(TargetsProduct(project.modules[0], "default", "default"));
    CHECK(!TargetsProduct(project.modules[0], "default", "qa"));
    CHECK(TargetsProduct(project.modules[0], "ohosTest", "qa"));
    CHECK(TargetsProduct(project.modules[1], "default", "qa"));
    Array<BuildArtifact> files;
    REQUIRE(FindBuildArtifacts(project, "qa", files, problem));
    REQUIRE(files.Count() == 1);
    CHECK_TEXT(files[0].kind.Data(), "har");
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

TEST_CASE(ProjectRejectsMalformedModuleDeclarations) {
    const String directory = ProjectScratch("Malformed");
    const char* const profiles[] = {
        R"({"modules":[null]})",
        R"({"modules":[{"name":"entry"}]})",
        R"({"modules":[{"name":" ","srcPath":"entry"}]})",
        R"({"modules":[{"name":"entry","srcPath":42}]})",
        R"({"modules":[{"name":"entry","srcPath":"entry"},{"name":"entry","srcPath":"other"}]})",
        R"({"modules":[{"name":"entry","srcPath":"entry","targets":[{}]}]})"
    };
    for (const char* profile : profiles) {
        REQUIRE(WriteProjectFile(directory, "build-profile.json5", profile));
        ProjectModel project;
        String problem;
        CHECK(!LoadProject(directory, project, problem));
        CHECK(problem.Contains("module"));
    }
}

TEST_CASE(ProjectArtifactsRejectIncompleteScan) {
    const String directory = ProjectScratch("Incomplete");
    REQUIRE(WriteSampleProject(directory));
    REQUIRE(WriteProjectFile(directory, "entry/build/default/outputs/default/entry.hap", "hap"));
    REQUIRE(WriteProjectFile(directory, "library/build/default/outputs/default", "not a directory"));
    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    Array<BuildArtifact> files;
    CHECK(!FindBuildArtifacts(project, "default", files, problem));
    CHECK(!problem.IsEmpty());
    CHECK(files.IsEmpty());
    CHECK(FindBuildArtifacts(project, "another", files, problem));
    CHECK(problem.IsEmpty());
    CHECK(files.IsEmpty());
}

TEST_CASE(ProjectArtifactsRespectTargetProducts) {
    const String directory = ProjectScratch("MappedTargets");
    REQUIRE(WriteProjectFile(directory, "build-profile.json5", R"({
        "modules":[{"name":"entry","srcPath":"entry","targets":[
            {"name":"phone","applyToProducts":["default"]},{"name":"pc","applyToProducts":["desktop"]}
        ]}]
    })"));
    REQUIRE(WriteProjectFile(directory, "entry/src/main/module.json5", R"({"module":{"type":"entry","deliveryWithInstall":true}})"));
    REQUIRE(WriteProjectFile(directory, "entry/build/default/outputs/phone/phone.hap", "phone"));
    REQUIRE(WriteProjectFile(directory, "entry/build/default/outputs/pc/pc.hap", "pc"));
    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    REQUIRE(project.modules.Count() == 1);
    CHECK(project.modules[0].deliveryWithInstall);
    CHECK(TargetsProduct(project.modules[0], "pc", "desktop"));
    CHECK(!TargetsProduct(project.modules[0], "pc", "default"));
    Array<BuildArtifact> files;
    REQUIRE(FindBuildArtifacts(project, "", files, problem));
    REQUIRE(files.Count() == 1);
    CHECK_TEXT(files[0].target.Data(), "phone");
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
