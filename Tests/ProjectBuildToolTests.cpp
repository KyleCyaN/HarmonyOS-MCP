#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Core/WideString.h"
#include "FakeDeveco.h"
#include "Mcp/Tool.h"
#include "ToolTestSupport.h"
#include "Tools/ProjectBuildTool.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

String JoinTexts(const Array<String>& texts) {
    String joined;
    joined.Reserve(texts.Count() * 8);
    for (size_t i = 0; i < texts.Count(); ++i) {
        if (i > 0) {
            joined.AppendCharacter(' ');
        }
        joined.Append(texts[i]);
    }
    return joined;
}

String BuildArguments(const String& directory, const char* moreMembers) {
    JsonValue member;
    if (moreMembers != nullptr) {
        JsonParseError error;
        if (!ParseJson(String(moreMembers), member, error)) {
            member = JsonValue::NewObject();
        }
    }
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), directory);
    for (size_t i = 0; i < member.Count(); ++i) {
        const JsonMember& entry = member.MemberAt(i);
        arguments.Set(entry.name, entry.value);
    }
    return arguments.Serialize();
}

bool MakeDirectory(const String& path) {
    uint32_t systemError = 0;
    return CreateDirectories(path, systemError);
}

bool MakeFile(const String& path) {
    uint32_t systemError = 0;
    const String parent = ParentOf(path);
    if (!parent.IsEmpty()) {
        CreateDirectories(parent, systemError);
    }
    return WriteWholeFile(path, String("data"), systemError);
}

bool SetPackageTime(const String& path, uint64_t time) {
    const WideString native(ExtendedPath(NormalizePath(path)));
    const HANDLE file = CreateFileW(native.Data(), FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    const FILETIME modified = {static_cast<DWORD>(time), static_cast<DWORD>(time >> 32)};
    const bool changed = SetFileTime(file, nullptr, nullptr, &modified) != FALSE;
    CloseHandle(file);
    return changed;
}

void PrepareSampleLayout(const String& directory) {
    MakeDirectory(JoinPath(directory, String("oh_modules")));
    MakeFile(JoinPath(directory, String("entry\\build\\default\\outputs\\default\\entry-default-unsigned.hap")));
}

}  // namespace

TEST_CASE(PackageSelectionRejectsAmbiguousTargets) {
    Array<BuildArtifact> candidates;
    BuildArtifact file;
    file.module = "entry";
    file.target = "first";
    file.kind = "hap";
    file.path = "first/entry-signed.hap";
    file.isSigned = true;
    candidates.Push(file);
    file.target = "second";
    file.path = "second/entry-unsigned.hap";
    file.isSigned = false;
    candidates.Push(file);
    Array<BuildArtifact> packages;
    String problem;
    CHECK(!SelectPackages(candidates, packages, problem));
    CHECK(problem.Contains("Ambiguous"));
}

TEST_CASE(PackageSelectionAcceptsLaterSigningAndRejectsStalePairs) {
    BuildArtifact input;
    input.module = "entry";
    input.kind = "hap";
    input.target = "default";
    input.path = "default/entry-default-unsigned.hap";
    input.modifiedTime = 100;
    BuildArtifact output = input;
    output.isSigned = true;
    output.path = "default/entry-default-signed.hap";
    output.modifiedTime = 101;
    Array<BuildArtifact> candidates;
    candidates.Push(input);
    candidates.Push(output);
    Array<BuildArtifact> packages;
    String problem;
    REQUIRE(SelectPackages(candidates, packages, problem));
    REQUIRE(packages.Count() == 1);
    CHECK(packages[0].isSigned);

    candidates[0] = output;
    candidates[1] = input;
    REQUIRE(SelectPackages(candidates, packages, problem));
    REQUIRE(packages.Count() == 1);
    CHECK(packages[0].isSigned);
    candidates[0].modifiedTime = 99;
    CHECK(!SelectPackages(candidates, packages, problem));
    candidates[0] = output;
    candidates[1].fresh = true;
    CHECK(!SelectPackages(candidates, packages, problem));
    candidates[1] = input;
    candidates[0].path = "default/old-signed.hap";
    CHECK(!SelectPackages(candidates, packages, problem));

    candidates[0] = output;
    candidates[0].fresh = true;
    candidates[1].fresh = true;
    candidates[0].modifiedTime = 99;
    CHECK(!SelectPackages(candidates, packages, problem));
    candidates[0].modifiedTime = 101;
    REQUIRE(SelectPackages(candidates, packages, problem));
    REQUIRE(packages.Count() == 1);
    CHECK(packages[0].isSigned);
    candidates[0].path = "default/ENTRY-default-SIGNED.HAP";
    REQUIRE(SelectPackages(candidates, packages, problem));
    CHECK(packages[0].isSigned);
    candidates[0].modifiedTime = 99;
    CHECK(!SelectPackages(candidates, packages, problem));
}

TEST_CASE(BuildOutputIgnoresChangeTimeOnlyForBuildAttribution) {
    BuildArtifact before;
    before.path = "entry/build/default/outputs/default/entry.hap";
    before.volumeSerial = 1;
    before.fileIndex = 2;
    before.byteCount = 256;
    before.modifiedTime = 100;
    before.changeTime = 101;
    BuildArtifact after = before;
    ++after.changeTime;
    CHECK(SameBuildOutput(before, after));
    CHECK(!SameArtifact(before, after));
    ++after.modifiedTime;
    CHECK(!SameBuildOutput(before, after));
    after = before;
    ++after.fileIndex;
    CHECK(!SameBuildOutput(before, after));
}

TEST_CASE(InstallSnapshotPinsAllPackagesAndRejectsReplacement) {
    FakeDeveco fake("InstallSnapshot");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    REQUIRE(MakeFile(JoinPath(directory, "entry/build/default/outputs/default/library.hsp")));
    String problem;
    ProjectModel project;
    REQUIRE(LoadProject(directory, project, problem));
    Array<BuildArtifact> packages;
    REQUIRE(FindBuildArtifacts(project, "default", packages, problem));
    REQUIRE(packages.Count() == 2);
    uint32_t error = 0;
    {
        InstallSnapshot snapshot;
        REQUIRE(snapshot.Prepare(fake.Settings(), directory, packages, problem));
        REQUIRE(snapshot.Paths().Count() == 2);
        const String parent = ParentOf(snapshot.Paths()[0]);
        CHECK(!MovePath(parent, parent + ".moved", error, false));
        for (const String& path : snapshot.Paths()) {
            String bytes;
            REQUIRE(ReadWholeFile(path, 16, bytes, error));
            CHECK_TEXT(bytes.Data(), "data");
            CHECK(!WriteWholeFile(path, "edit", error));
            CHECK(!MovePath(path, path + ".old", error, false));
        }
    }
    // Preserve size and last-write timestamp, but keep the original file alive
    // under a second name so that the replacement must have a new file ID.
    const BuildArtifact original = packages.Last();
    REQUIRE(MovePath(original.path, original.path + ".old", error, false));
    REQUIRE(WriteWholeFile(original.path, "edit", error));
    REQUIRE(SetPackageTime(original.path, original.modifiedTime));
    BuildArtifact replacement;
    replacement.path = original.path;
    REQUIRE(InspectArtifact(replacement, problem));
    REQUIRE(replacement.byteCount == original.byteCount);
    REQUIRE(replacement.modifiedTime == original.modifiedTime);
    CHECK(replacement.fileIndex != original.fileIndex);
    InstallSnapshot snapshot;
    CHECK(!snapshot.Prepare(fake.Settings(), directory, packages, problem));
    CHECK(snapshot.Paths().IsEmpty());
    CHECK(WriteWholeFile(packages[0].path, "released", error));
}

TEST_CASE(InstallPackagesRechecksEntireSelection) {
    FakeDeveco fake("PackageSelectionRecheck");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    const String output = JoinPath(directory, "entry/build/default/outputs/default");
    REQUIRE(MakeFile(JoinPath(output, "library.hsp")));
    String problem;
    ProjectModel project;
    REQUIRE(LoadProject(directory, project, problem));
    Array<BuildArtifact> packages;
    REQUIRE(FindBuildArtifacts(project, "default", packages, problem));
    REQUIRE(packages.Count() == 2);
    Array<String> paths;
    REQUIRE(CheckInstallPackages(fake.Settings(), directory, packages, paths, problem));
    REQUIRE(paths.Count() == 2);
    const BuildArtifact original = packages.Last();
    packages.Last().kind = original.kind == "hap" ? "hsp" : "hap";
    CHECK(!CheckInstallPackages(fake.Settings(), directory, packages, paths, problem));
    CHECK(paths.IsEmpty());
    packages.Last() = original;
    packages.Last().path = JoinPath(directory, "oh-package.json5");
    CHECK(!CheckInstallPackages(fake.Settings(), directory, packages, paths, problem));
    CHECK(problem.Contains("Only .hap and .hsp"));
    packages.Last().path = JoinPath(fake.Settings().projectRoots[0], "other." + original.kind);
    REQUIRE(MakeFile(packages.Last().path));
    CHECK(!CheckInstallPackages(fake.Settings(), directory, packages, paths, problem));
    CHECK(problem.Contains("outside the project"));
    packages.Last() = original;
    uint32_t error = 0;
    REQUIRE(WriteWholeFile(original.path, "changed package", error));
    CHECK(!CheckInstallPackages(fake.Settings(), directory, packages, paths, problem));
    CHECK(paths.IsEmpty());
    CHECK(problem.Contains("changed"));
}

TEST_CASE(RequiredPackagesRespectProductAndDelivery) {
    ProjectModel project;
    ProjectModule entry;
    entry.name = "main";
    entry.type = "entry";
    project.modules.Push(entry);
    ProjectModule feature;
    feature.name = "details";
    feature.type = "feature";
    feature.deliveryWithInstall = true;
    feature.targets.Push("default");
    TargetProducts mapping;
    mapping.target = "default";
    mapping.products.Push("phone");
    feature.targetProducts.Push(mapping);
    project.modules.Push(feature);
    BuildArtifact main;
    main.module = "main";
    main.kind = "hap";
    main.target = "default";
    Array<BuildArtifact> packages;
    packages.Push(main);
    String problem;
    CHECK(CheckRequiredPackages(project, "tablet", packages, problem));
    CHECK(!CheckRequiredPackages(project, "phone", packages, problem));
    CHECK(problem.Contains("details"));
    project.modules.Last().deliveryWithInstall = false;
    CHECK(CheckRequiredPackages(project, "phone", packages, problem));
    project.modules.Last().deliveryWithInstall = true;
    project.modules.Last().type = "shared";
    BuildArtifact shared = main;
    shared.module = "details";
    packages.Push(shared);
    CHECK(!CheckRequiredPackages(project, "phone", packages, problem));
    packages.Last().kind = "hsp";
    CHECK(CheckRequiredPackages(project, "phone", packages, problem));
    packages[0].target = "ohosTest";
    CHECK(!CheckRequiredPackages(project, "phone", packages, problem));
    packages[0].target = "default";
    project.modules[0].type = "";
    CHECK(CheckRequiredPackages(project, "phone", packages, problem));
    project.modules[0].type = "feature";
    CHECK(!CheckRequiredPackages(project, "phone", packages, problem));
}

TEST_CASE(RequiredPackagesRejectExtraOutputsOfTheWrongKind) {
    ProjectModel project;
    ProjectModule entry;
    entry.name = "main";
    entry.type = "entry";
    project.modules.Push(entry);
    ProjectModule library;
    library.name = "library";
    library.type = "har";
    project.modules.Push(library);
    BuildArtifact main;
    main.module = "main";
    main.kind = "hap";
    main.target = "default";
    Array<BuildArtifact> packages;
    packages.Push(main);
    String problem;
    REQUIRE(CheckRequiredPackages(project, "default", packages, problem));

    BuildArtifact extra = main;
    extra.module = "library";
    packages.Push(extra);
    CHECK(!CheckRequiredPackages(project, "default", packages, problem));
    packages.Last().kind = "hsp";
    CHECK(!CheckRequiredPackages(project, "default", packages, problem));
    packages.Last().module = "main";
    CHECK(!CheckRequiredPackages(project, "default", packages, problem));
    project.modules.Last().type = "shared";
    packages.Last().module = "library";
    CHECK(CheckRequiredPackages(project, "default", packages, problem));
    packages.Last().kind = "hap";
    CHECK(!CheckRequiredPackages(project, "default", packages, problem));
}

TEST_CASE(BuildArgumentsHap) {
    CHECK(!CreateProjectBuildTool()->Describe().idempotent);
    BuildSettings settings;
    CHECK_TEXT(JoinTexts(MakeBuildArguments(settings)).Data(),
               "assembleHap --mode module -p product=default -p buildMode=debug --no-daemon");

    settings.moduleName = "entry";
    CHECK_TEXT(JoinTexts(MakeBuildArguments(settings)).Data(),
               "assembleHap --mode module -p product=default -p module=entry@default -p buildMode=debug --no-daemon");
}

TEST_CASE(BuildArgumentsApp) {
    BuildSettings settings;
    settings.kind = "app";
    settings.mode = "release";
    settings.moduleName = "entry";
    CHECK_TEXT(JoinTexts(MakeBuildArguments(settings)).Data(),
               "assembleApp --mode project -p product=default -p buildMode=release --no-daemon");
}

TEST_CASE(BuildToolSucceeds) {
    FakeDeveco fake("ProjectBuildSucceeds");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    const String dir = JoinPath(directory, "entry\\build\\default\\outputs\\default");
    REQUIRE(MakeFile(JoinPath(dir, "entry-default-signed.hap")));
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", JoinPath(dir, "entry-default-unsigned.hap"));
    write.SetText("content", "new build");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "assembleHap");
    rule.SetText("output", "> hvigor BUILD SUCCESSFUL in 20 s 87 ms");
    rule.Set("writeFile", write);
    JsonValue rules = JsonValue::NewArray();
    rules.Push(rule);
    fake.SetNodeRules(rules.Serialize().Data());

    JobManager jobs;
    const ToolResult toolResult = CallTool(CreateProjectBuildTool(), BuildArguments(directory, "{}").Data(), &fake.Settings(), &jobs);
    CHECK(!toolResult.IsError());
    const JsonValue data = DataOf(toolResult);
    CHECK_TEXT(data.GetText(String("state")).Data(), "succeeded");
    const JsonValue* result = data.Find(String("result"));
    REQUIRE(result != nullptr);
    CHECK(result->GetBoolean(String("succeeded")));
    CHECK_TEXT(result->GetText(String("duration")).Data(), "20 s 87 ms");
    const JsonValue* artifacts = result->Find(String("artifacts"));
    REQUIRE(artifacts != nullptr);
    REQUIRE(artifacts->Count() == 1);
    CHECK(!artifacts->ItemAt(0).GetBoolean("signed"));
    CHECK_TEXT(artifacts->ItemAt(0).GetText("target").Data(), "default");
    CHECK_INTEGER(fake.NodeCalls().Count(), 1);
}

TEST_CASE(BuildToolFindsImplicitTargetForNonDefaultProduct) {
    FakeDeveco fake("ImplicitProductTarget");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    uint32_t error = 0;
    const char* profile = R"({"app":{"products":[{"name":"phone"}]},"modules":[{"name":"entry","srcPath":"./entry"}]})";
    REQUIRE(WriteWholeFile(JoinPath(directory, "build-profile.json5"), profile, error));
    REQUIRE(MakeDirectory(JoinPath(directory, "oh_modules")));
    const String output = JoinPath(directory, "entry/build/phone/outputs/mobile/entry-mobile-unsigned.hap");
    REQUIRE(MakeDirectory(ParentOf(output)));
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", output);
    write.SetText("content", "new build");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "assembleHap");
    rule.SetText("output", "> hvigor BUILD SUCCESSFUL in 1 s");
    rule.Set("writeFile", Move(write));
    JsonValue rules = JsonValue::NewArray();
    rules.Push(Move(rule));
    fake.SetNodeRules(rules.Serialize().Data());

    JobManager jobs;
    const String arguments = BuildArguments(directory, R"({"product":"phone","module":"entry","target":"mobile"})");
    const ToolResult reply = CallTool(CreateProjectBuildTool(), arguments.Data(), &fake.Settings(), &jobs);
    REQUIRE(!reply.IsError());
    const JsonValue data = DataOf(reply);
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    const JsonValue* files = result->Find("artifacts");
    REQUIRE(files != nullptr);
    REQUIRE(files->Count() == 1);
    CHECK_TEXT(files->ItemAt(0).GetText("target").Data(), "mobile");
    CHECK(SamePath(files->ItemAt(0).GetText("path"), output));
}

TEST_CASE(BuildToolReusesOnlyMatchingDevEco26Task) {
    FakeDeveco fake("IncrementalHvigor");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    PrepareSampleLayout(directory);
    REQUIRE(MakeFile(JoinPath(directory, "entry\\build\\default\\outputs\\default\\entry-default-signed.hap")));
    JobManager jobs;
    const char* const markers[] = {
        "> hvigor UP-TO-DATE :entry:other@PackageHap...  ",
        "> hvigor UP-TO-DATE :entry:default@PackageHapMetadata...  ",
        "> hvigor UP-TO-DATE :entry:default@PackageHap...  "
    };
    for (size_t i = 0; i < 3; ++i) {
        JsonValue rule = JsonValue::NewObject();
        rule.SetText("match", "assembleHap");
        rule.SetText("output", String(markers[i]) + "\n> hvigor Finished :entry:default@SignHap... after 1 ms\n> hvigor BUILD SUCCESSFUL in 1 s");
        JsonValue rules = JsonValue::NewArray();
        rules.Push(rule);
        fake.SetNodeRules(rules.Serialize().Data());
        const ToolResult reply = CallTool(CreateProjectBuildTool(), BuildArguments(directory, "{}").Data(), &fake.Settings(), &jobs);
        REQUIRE(!reply.IsError());
        const JsonValue data = DataOf(reply);
        const JsonValue* result = data.Find("result");
        REQUIRE(result != nullptr);
        const JsonValue* files = result->Find("artifacts");
        REQUIRE(files != nullptr);
        REQUIRE(files->Count() == (i == 2 ? 1u : 0u));
        if (i == 2) {
            CHECK(!files->ItemAt(0).GetBoolean("signed"));
        }
    }
}

TEST_CASE(BuildToolReusesCachedPairOnlyAfterPackageAndSign) {
    FakeDeveco fake("CachedSignedPair");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    REQUIRE(MakeFile(JoinPath(directory, "entry\\build\\default\\outputs\\default\\entry-default-signed.hap")));
    fake.SetNodeRules(R"json([{"match":"assembleHap","output":"> hvigor UP-TO-DATE :entry:default@PackageHap...\n> hvigor UP-TO-DATE :entry:default@SignHap...\n> hvigor BUILD SUCCESSFUL in 1 s"}])json");

    BuildSettings settings;
    settings.projectDirectory = directory;
    Event cancellation;
    JobProgress progress;
    JsonValue result;
    Array<BuildArtifact> packages;
    REQUIRE(RunBuild(fake.Settings(), settings, cancellation, progress, result, &packages));
    REQUIRE(packages.Count() == 1);
    CHECK(packages[0].isSigned);
    CHECK(!packages[0].fresh);
}

TEST_CASE(BuildToolKeepsCachedTargetAlongsideFreshTarget) {
    FakeDeveco fake("MixedTargetBuild");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    uint32_t error = 0;
    const char* profile = R"json({
        "app":{"products":[{"name":"default"}]},
        "modules":[{"name":"entry","srcPath":"./entry","targets":[{"name":"default"},{"name":"other"}]}]
    })json";
    REQUIRE(WriteWholeFile(JoinPath(directory, "build-profile.json5"), profile, error));
    PrepareSampleLayout(directory);
    REQUIRE(MakeFile(JoinPath(directory, "entry\\build\\default\\outputs\\other\\entry-other-unsigned.hap")));
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", JoinPath(directory, "entry\\build\\default\\outputs\\default\\entry-default-unsigned.hap"));
    write.SetText("content", "rebuilt default");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "assembleHap");
    rule.SetText("output", "> hvigor UP-TO-DATE :entry:other@PackageHap...\n> hvigor BUILD SUCCESSFUL in 1 s");
    rule.Set("writeFile", write);
    JsonValue rules = JsonValue::NewArray();
    rules.Push(rule);
    fake.SetNodeRules(rules.Serialize().Data());

    BuildSettings settings;
    settings.projectDirectory = directory;
    Event cancellation;
    JobProgress progress;
    JsonValue result;
    Array<BuildArtifact> packages;
    CHECK(!RunBuild(fake.Settings(), settings, cancellation, progress, result, &packages));
    CHECK(result.GetText("problem").Contains("Ambiguous"));
    const JsonValue* files = result.Find("artifacts");
    REQUIRE(files != nullptr);
    REQUIRE(files->Count() == 2);
    CHECK_TEXT(files->ItemAt(0).GetText("target").Data(), "default");
    CHECK_TEXT(files->ItemAt(1).GetText("target").Data(), "other");
}

TEST_CASE(BuildToolRejectsIncompleteOutputScan) {
    FakeDeveco fake("BuildOutputScan");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    REQUIRE(MakeFile(JoinPath(directory, "entry/build/default/outputs/default")));
    BuildSettings settings;
    settings.projectDirectory = directory;
    Event cancellation;
    JobProgress progress;
    JsonValue result;
    CHECK(!RunBuild(fake.Settings(), settings, cancellation, progress, result));
    CHECK(!result.GetBoolean("succeeded"));
    CHECK(!result.GetText("problem").IsEmpty());
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
}

TEST_CASE(BuildToolRejectsScopeChangedToPreexistingOutput) {
    FakeDeveco fake("ChangedBuildScope");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    REQUIRE(MakeFile(JoinPath(directory, "entry/build/default/outputs/other/old.hap")));
    JsonValue write = JsonValue::NewObject();
    write.SetText("path", JoinPath(directory, "build-profile.json5"));
    write.SetText("content", R"({"app":{"products":[{"name":"default"}]},"modules":[
        {"name":"entry","srcPath":"entry","targets":[{"name":"other"}]}]})");
    JsonValue rule = JsonValue::NewObject();
    rule.SetText("match", "assembleHap");
    rule.SetText("output", "> hvigor BUILD SUCCESSFUL in 1 s");
    rule.Set("writeFile", Move(write));
    JsonValue rules = JsonValue::NewArray();
    rules.Push(Move(rule));
    fake.SetNodeRules(rules.Serialize().Data());
    BuildSettings settings;
    settings.projectDirectory = directory;
    Event cancellation;
    JobProgress progress;
    JsonValue result;
    Array<BuildArtifact> packages;
    CHECK(!RunBuild(fake.Settings(), settings, cancellation, progress, result, &packages));
    CHECK(!result.GetBoolean("succeeded"));
    CHECK(result.GetText("problem").Contains("changed during the build"));
    CHECK(packages.IsEmpty());
}

TEST_CASE(BuildToolRejectsStaleMixedCaseSignatureWithoutInstall) {
    FakeDeveco fake("StaleSignature");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    const String output = JoinPath(directory, "entry/build/default/outputs/default");
    const String signedPath = JoinPath(output, "ENTRY-default-SIGNED.HAP");
    REQUIRE(MakeFile(signedPath));
    REQUIRE(SetPackageTime(signedPath, 130000000000000000ULL));
    fake.SetNodeRules(R"([{"match":"assembleHap","output":"> hvigor UP-TO-DATE :entry:default@PackageHap...\n> hvigor UP-TO-DATE :entry:default@SignHap...\n> hvigor BUILD SUCCESSFUL in 1 s"}])");
    JobManager jobs;
    const ToolResult reply = CallTool(CreateProjectBuildTool(), BuildArguments(directory, "{}").Data(), &fake.Settings(), &jobs);
    REQUIRE(reply.IsError());
    CHECK(TextOf(reply).Contains("predates"));
}

TEST_CASE(BuildToolAttributesCachedAppAndHarToMatchingTasks) {
    FakeDeveco fake("BuildAppHar");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    REQUIRE(MakeFile(JoinPath(directory, "build/outputs/default/sample-default-unsigned.app")));
    REQUIRE(MakeFile(JoinPath(directory, "build/outputs/default/sample-default-signed.app")));
    REQUIRE(MakeFile(JoinPath(directory, "entry/build/default/outputs/default/outputs/library.har")));
    const struct {
        const char* kind;
        const char* tasks;
        size_t expected;
    } cases[] = {
        {"app", "> hvigor UP-TO-DATE ::PackageApp...\n> hvigor UP-TO-DATE ::SignApp...", 2},
        {"app", "> hvigor UP-TO-DATE ::PackageApp...", 1},
        {"app", "> hvigor UP-TO-DATE :entry:default@PackageApp...", 0},
        {"app", "> hvigor UP-TO-DATE ::PackageAppMetadata...", 0},
        {"har", "> hvigor UP-TO-DATE :entry:default@PackageHar...", 1},
        {"har", "> hvigor UP-TO-DATE :entry@default:PackageHar", 1},
        {"har", "> hvigor UP-TO-DATE :other:default@PackageHar...", 0},
        {"har", "> hvigor UP-TO-DATE :entry:other@PackageHar...", 0}
    };
    BuildSettings settings;
    settings.projectDirectory = directory;
    Event cancellation;
    JobProgress progress;
    for (const auto& item : cases) {
        settings.kind = item.kind;
        JsonValue rule = JsonValue::NewObject();
        rule.SetText("match", settings.kind == "app" ? "assembleApp" : "assembleHar");
        rule.SetText("output", String(item.tasks) + "\n> hvigor BUILD SUCCESSFUL in 1 s");
        JsonValue rules = JsonValue::NewArray();
        rules.Push(Move(rule));
        fake.SetNodeRules(rules.Serialize().Data());
        JsonValue result;
        REQUIRE(RunBuild(fake.Settings(), settings, cancellation, progress, result));
        const JsonValue* artifacts = result.Find("artifacts");
        REQUIRE(artifacts != nullptr);
        REQUIRE(artifacts->Count() == item.expected);
        if (settings.kind == "app" && item.expected == 1) {
            CHECK(!artifacts->ItemAt(0).GetBoolean("signed"));
        }
    }
}

TEST_CASE(BuildToolInstallsFirst) {
    FakeDeveco fake("ProjectBuildInstalls");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "Fresh");
    REQUIRE(!directory.IsEmpty());
    fake.SetNodeRules(
        "[{\"match\":\"install --all\",\"output\":\"ok\"},"
        "{\"match\":\"assembleHap\",\"output\":\"> hvigor BUILD SUCCESSFUL in 1 s \"}]");

    JobManager jobs;
    const ToolResult toolResult = CallTool(CreateProjectBuildTool(), BuildArguments(directory, "{}").Data(), &fake.Settings(), &jobs);
    CHECK(!toolResult.IsError());
    const JsonValue calls = fake.NodeCalls();
    CHECK_INTEGER(calls.Count(), 2);
    CHECK(CallLine(calls, 0).Contains(String("install --all")));
    const JsonValue data = DataOf(toolResult);
    const JsonValue* result = data.Find(String("result"));
    REQUIRE(result != nullptr);
    CHECK(!result->GetText(String("hint")).IsEmpty());
}

TEST_CASE(BuildToolInstallFails) {
    FakeDeveco fake("ProjectBuildInstallFails");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "FreshFails");
    REQUIRE(!directory.IsEmpty());
    fake.SetNodeRules("[{\"match\":\"install --all\",\"exitCode\":1,\"errorOutput\":\"Error Message: network\"}]");

    JobManager jobs;
    const ToolResult toolResult = CallTool(CreateProjectBuildTool(), BuildArguments(directory, "{}").Data(), &fake.Settings(), &jobs);
    CHECK(toolResult.IsError());
    const JsonValue data = DataOf(toolResult);
    const JsonValue* result = data.Find(String("result"));
    REQUIRE(result != nullptr);
    CHECK_TEXT(result->GetText(String("problem")).Data(), "The dependencies could not be installed: network");
    CHECK_INTEGER(fake.NodeCalls().Count(), 1);
}

TEST_CASE(BuildToolReportsErrors) {
    FakeDeveco fake("ProjectBuildErrors");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    fake.SetNodeRules(
        "[{\"match\":\"assembleHap\",\"exitCode\":255,"
        "\"errorOutput\":\"> hvigor ERROR: 10505001 ArkTS Compiler Error\\nError Message: Type 'number' is not assignable to type 'string'. At File: F:/P/Index.ets:9:47\\n> hvigor ERROR: BUILD FAILED in 9 s 393 ms \\n\"}]");

    JobManager jobs;
    const ToolResult toolResult = CallTool(CreateProjectBuildTool(), BuildArguments(directory, "{}").Data(), &fake.Settings(), &jobs);
    CHECK(toolResult.IsError());
    const JsonValue data = DataOf(toolResult);
    const JsonValue* result = data.Find(String("result"));
    REQUIRE(result != nullptr);
    CHECK_INTEGER(result->GetInteger(String("errorCount")), 1);
    CHECK(result->Find(String("log")) == nullptr);
    const JsonValue* problems = result->Find(String("problems"));
    REQUIRE(problems != nullptr);
    REQUIRE(problems->Count() >= 1);
    const JsonValue& first = problems->ItemAt(0);
    CHECK_INTEGER(first.GetInteger(String("line")), 9);
    CHECK_TEXT(first.GetText(String("code")).Data(), "10505001");
}

TEST_CASE(BuildToolUnknownFailure) {
    FakeDeveco fake("ProjectBuildUnknown");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    fake.SetNodeRules("[{\"match\":\"assembleHap\",\"exitCode\":1,\"output\":\"something strange\"}]");

    JobManager jobs;
    const ToolResult toolResult = CallTool(CreateProjectBuildTool(), BuildArguments(directory, "{}").Data(), &fake.Settings(), &jobs);
    CHECK(toolResult.IsError());
    const JsonValue data = DataOf(toolResult);
    const JsonValue* result = data.Find(String("result"));
    REQUIRE(result != nullptr);
    CHECK(result->GetText(String("log")).Contains(String("something strange")));
}

TEST_CASE(BuildToolChecksNames) {
    FakeDeveco fake("ProjectBuildNames");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "App");
    REQUIRE(!directory.IsEmpty());
    PrepareSampleLayout(directory);
    fake.SetNodeRules("[{\"match\":\"assembleHap\",\"output\":\"> hvigor BUILD SUCCESSFUL in 1 s \"}]");

    JobManager jobs;
    const ToolResult unknownModule = CallTool(
        CreateProjectBuildTool(), BuildArguments(directory, "{\"module\":\"nope\"}").Data(), &fake.Settings(), &jobs);
    CHECK(unknownModule.IsError());
    CHECK_TEXT(TextOf(unknownModule).Data(), "The project has no module named nope.");

    const ToolResult unknownTarget = CallTool(
        CreateProjectBuildTool(), BuildArguments(directory, "{\"module\":\"entry\",\"target\":\"x\"}").Data(), &fake.Settings(), &jobs);
    CHECK(unknownTarget.IsError());
    CHECK_TEXT(TextOf(unknownTarget).Data(), "The module entry has no target named x.");

    const ToolResult targetWithoutModule = CallTool(
        CreateProjectBuildTool(), BuildArguments(directory, "{\"target\":\"x\"}").Data(), &fake.Settings(), &jobs);
    CHECK(targetWithoutModule.IsError());
    CHECK_TEXT(TextOf(targetWithoutModule).Data(), "The parameter target needs the parameter module.");

    const ToolResult unknownProduct = CallTool(
        CreateProjectBuildTool(), BuildArguments(directory, "{\"product\":\"x\"}").Data(), &fake.Settings(), &jobs);
    CHECK(unknownProduct.IsError());
    CHECK_TEXT(TextOf(unknownProduct).Data(), "The project has no product named x.");
}

}  // namespace HarmonyMcp
