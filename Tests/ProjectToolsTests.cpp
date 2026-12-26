#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"

#include "Tools/ProjectTools.h"
#include "Tools/ProjectSupport.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

String ProjectArguments(const String& directory, const char* moreMembers) {
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), directory);
    if (moreMembers != nullptr && moreMembers[0] != '\0') {
        JsonValue more;
        JsonParseError parseError;
        if (ParseJson(String(moreMembers), more, parseError) && more.IsObject()) {
            for (size_t i = 0; i < more.Count(); ++i) {
                const JsonMember& member = more.MemberAt(i);
                arguments.Set(member.name, member.value);
            }
        }
    }
    return arguments.Serialize();
}

bool WriteFile(const String& path, const char* content) {
    uint32_t systemError = 0;
    if (!CreateDirectories(ParentOf(path), systemError)) {
        return false;
    }
    return WriteWholeFile(path, String(content), systemError);
}

bool LinkTestDirectory(const String& link, const String& target) {
    const WideString native(link);
    const WideString destination(target);
    const DWORD flags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (CreateSymbolicLinkW(native.Data(), destination.Data(), flags)) {
        return true;
    }
    const DWORD error = GetLastError();
    // Developer Mode or elevation is required on some Windows installations.
    CHECK(error == ERROR_PRIVILEGE_NOT_HELD || error == ERROR_INVALID_PARAMETER || error == ERROR_ACCESS_DENIED);
    return false;
}

}  // namespace

TEST_CASE(ProjectInfoTool) {
    FakeDeveco fake("ProjectInfo");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    REQUIRE(WriteFile(JoinPath(project, String("entry\\build\\default\\outputs\\default\\entry-default-unsigned.hap")), "x"));

    const ToolResult result = CallTool(CreateProjectInfoTool(), ProjectArguments(project, "").Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("bundleName")).Data(), "com.example.sample");
    const JsonValue* artifacts = data.Find(String("artifacts"));
    REQUIRE(artifacts != nullptr);
    REQUIRE(artifacts->Count() == 1);
    const JsonValue& artifact = artifacts->ItemAt(0);
    CHECK_TEXT(artifact.GetText(String("kind")).Data(), "hap");
    CHECK(!artifact.GetBoolean(String("signed"), true));
    CHECK_INTEGER(artifact.GetInteger(String("byteCount")), 1);
}

TEST_CASE(ProjectInfoMissing) {
    FakeDeveco fake("ProjectInfoMissing");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    const String empty = JoinPath(project, String("empty"));
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(empty, systemError));

    const ToolResult result = CallTool(CreateProjectInfoTool(), ProjectArguments(empty, "").Data(), &fake.Settings(), nullptr);
    CHECK(result.IsError());
}

TEST_CASE(ProjectInfoShowsEffectiveProductBundle) {
    FakeDeveco fake("ProjectInfoEffectiveBundle");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    REQUIRE(WriteFile(JoinPath(project, "build-profile.json5"),
                      R"({"app":{"products":[{"name":"qa","bundleName":"com.example.qa"}]},"modules":[]})"));
    const ToolResult info = CallTool(CreateProjectInfoTool(), ProjectArguments(project, R"({"product":"qa"})").Data(),
                                     &fake.Settings(), nullptr);
    REQUIRE(!info.IsError());
    const JsonValue data = DataOf(info);
    CHECK_TEXT(data.GetText("bundleName").Data(), "com.example.sample");
    CHECK_TEXT(data.GetText("effectiveBundleName").Data(), "com.example.qa");
}

TEST_CASE(ProjectDependenciesDescribeInstallSideEffects) {
    const ToolDescription description = CreateProjectDependenciesTool()->Describe();
    CHECK(description.destructive);
    CHECK(description.openWorld);
    CHECK(!description.readOnly);
}

TEST_CASE(ProjectDependenciesList) {
    FakeDeveco fake("ProjectDependenciesList");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    fake.SetNodeRules(
        "[{\"match\":\"pm-cli.js list\",\"output\":\"ohpm list\\n\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80 @ohos/lottie 2.0.38\\n\"}]");

    const ToolResult result = CallTool(CreateProjectDependenciesTool(), ProjectArguments(project, "").Data(), &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* dependencies = data.Find(String("dependencies"));
    REQUIRE(dependencies != nullptr);
    REQUIRE(dependencies->Count() == 1);
    CHECK_TEXT(dependencies->ItemAt(0).GetText(String("name")).Data(), "@ohos/lottie");
    CHECK_TEXT(dependencies->ItemAt(0).GetText(String("version")).Data(), "2.0.38");
}

TEST_CASE(ProjectDependenciesRejectRedirectedModule) {
    FakeDeveco fake("ProjectDependenciesRedirect");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    const String other = CreateSampleProject(fake, "Other");
    REQUIRE(!project.IsEmpty() && !other.IsEmpty());
    const String link = JoinPath(project, "library");
    REQUIRE(WriteFile(JoinPath(project, "build-profile.json5"), R"({"modules":[{"name":"lib","srcPath":"library"}]})"));
    ProjectModel model;
    String problem;
    REQUIRE(ReloadProject(fake.Settings(), project, true, model, problem));
    JobManager jobs;
    const ToolResult missing = CallTool(CreateProjectDependenciesTool(), ProjectArguments(project, R"({"module":"lib"})").Data(),
                                        &fake.Settings(), &jobs);
    CHECK(missing.IsError());
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    if (!LinkTestDirectory(link, JoinPath(other, "entry"))) {
        return;
    }
    CHECK(!ReloadProject(fake.Settings(), project, true, model, problem));
    CHECK(problem.Contains("redirected"));
    const ToolResult list = CallTool(CreateProjectDependenciesTool(), ProjectArguments(project, R"({"module":"lib"})").Data(),
                                     &fake.Settings(), &jobs);
    const ToolResult install = CallTool(CreateProjectDependenciesTool(),
        ProjectArguments(project, R"({"action":"install","module":"lib"})").Data(), &fake.Settings(), &jobs);
    CHECK(list.IsError());
    CHECK(install.IsError());
    CHECK_INTEGER(fake.NodeCalls().Count(), 0);
    uint32_t error = 0;
    CHECK(RemoveEmptyDirectory(link, error));
}

TEST_CASE(ProjectCacheDirectoriesRejectRedirection) {
    FakeDeveco fake("ProjectCacheRedirection");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    String checked;
    String problem;
    CHECK(!fake.Settings().PrepareCacheDirectory("..", checked, problem));
    CHECK(!fake.Settings().PrepareCacheDirectory("a\\b", checked, problem));
    const char* const names[] = {"home", "hvigor", "npm", "lint", "transfer"};
    for (const char* name : names) {
        const String link = JoinPath(fake.Settings().cacheRoot, name);
        if (!LinkTestDirectory(link, project)) {
            return;
        }
        CHECK(!fake.Settings().PrepareCacheDirectory(name, checked, problem));
        CHECK(checked.IsEmpty());
        CHECK(!problem.IsEmpty());
        if (String(name) == "lint") {
            JobManager jobs;
            const ToolResult lint = CallTool(CreateProjectLintTool(), ProjectArguments(project, "").Data(), &fake.Settings(), &jobs);
            CHECK(lint.IsError());
            CHECK_INTEGER(fake.NodeCalls().Count(), 0);
        }
        uint32_t error = 0;
        REQUIRE(RemoveEmptyDirectory(link, error));
    }
}

TEST_CASE(ProjectDependenciesInstall) {
    FakeDeveco fake("ProjectDependenciesInstall");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());

    fake.SetNodeRules("[{\"match\":\"install --all\",\"output\":\"install completed\"}]");
    JobManager jobs;
    const ToolResult installed = CallTool(
        CreateProjectDependenciesTool(),
        ProjectArguments(project, "{\"action\":\"install\"}").Data(),
        &fake.Settings(),
        &jobs);
    CHECK(!installed.IsError());
    const JsonValue installedData = DataOf(installed);
    CHECK_TEXT(installedData.GetText(String("state")).Data(), "succeeded");
    const JsonValue* jobResult = installedData.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK(jobResult->GetBoolean(String("installed"), false));

    fake.SetNodeRules(
        "[{\"match\":\"install @ohos/x\",\"exitCode\":1,\"errorOutput\":\"Error Message: FetchPackageInfo: \\\"@ohos/x\\\" failed\"}]");
    const ToolResult failed = CallTool(
        CreateProjectDependenciesTool(),
        ProjectArguments(project, "{\"action\":\"install\",\"package\":\"@ohos/x\"}").Data(),
        &fake.Settings(),
        &jobs);
    CHECK(failed.IsError());
    const JsonValue failedData = DataOf(failed);
    const JsonValue* failedResult = failedData.Find(String("result"));
    REQUIRE(failedResult != nullptr);
    CHECK(failedResult->GetText(String("problem")).Contains(String("FetchPackageInfo")));

    const ToolResult invalidPackage = CallTool(
        CreateProjectDependenciesTool(),
        ProjectArguments(project, "{\"action\":\"install\",\"package\":\"--registry\"}").Data(),
        &fake.Settings(),
        &jobs);
    CHECK(invalidPackage.IsError());
    CHECK_TEXT(TextOf(invalidPackage).Data(), "The package name is not valid.");

    const ToolResult unknownModule = CallTool(
        CreateProjectDependenciesTool(),
        ProjectArguments(project, "{\"action\":\"install\",\"module\":\"nope\"}").Data(),
        &fake.Settings(),
        &jobs);
    CHECK(unknownModule.IsError());
    CHECK_TEXT(TextOf(unknownModule).Data(), "The project has no module named nope.");
}

TEST_CASE(ProjectCleanTool) {
    FakeDeveco fake("ProjectClean");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    fake.SetNodeRules("[{\"match\":\"hvigorw.js clean\",\"output\":\"> hvigor BUILD SUCCESSFUL in 1 s 2 ms\"}]");

    JobManager jobs;
    const ToolResult result = CallTool(CreateProjectCleanTool(), ProjectArguments(project, "").Data(), &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("state")).Data(), "succeeded");
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK(jobResult->GetBoolean(String("succeeded"), false));
}

TEST_CASE(ProjectLintTool) {
    FakeDeveco fake("ProjectLint");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    fake.SetNodeRules("[{\"match\":\"index.js\",\"output\":\"no config\"}]");

    JobManager jobs;
    const ToolResult result = CallTool(CreateProjectLintTool(), ProjectArguments(project, "").Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK(jobResult->GetText(String("problem")).StartsWith(String("The code linter gave no report: no config")));

    REQUIRE(!fake.Settings().projectRoots.IsEmpty());
    const String outside = fake.Settings().projectRoots[0];
    JsonValue outsideArguments = JsonValue::NewObject();
    outsideArguments.SetText(String("project"), project);
    outsideArguments.SetText(String("path"), outside);
    const ToolResult outsideResult = CallTool(
        CreateProjectLintTool(), outsideArguments.Serialize().Data(), &fake.Settings(), &jobs);
    CHECK(outsideResult.IsError());
    CHECK(TextOf(outsideResult).StartsWith(String("The path does not exist inside of the project: ")));
}

TEST_CASE(ProjectLintRejectsNonzeroExitAndMalformedJsonRecords) {
    FakeDeveco fake("ProjectLintBadResult");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    const String arguments = ProjectArguments(project, "");
    JobManager jobs;
    fake.SetNodeRules(R"([{"match":"index.js","lintReport":"[]","exitCode":2,"errorOutput":"engine failed"}])");
    const ToolResult failed = CallTool(CreateProjectLintTool(), arguments.Data(), &fake.Settings(), &jobs);
    CHECK(failed.IsError());
    CHECK(TextOf(failed).Contains("exit code 2"));
    CHECK(TextOf(failed).Contains("engine failed"));
    fake.SetNodeRules(R"([{"match":"index.js","lintReport":"[{}]"}])");
    CHECK(CallTool(CreateProjectLintTool(), arguments.Data(), &fake.Settings(), &jobs).IsError());
    Array<DirectoryEntry> entries;
    uint32_t error = 0;
    REQUIRE(ListDirectory(JoinPath(fake.Settings().cacheRoot, "lint"), entries, error));
    CHECK(entries.IsEmpty());
}

TEST_CASE(ProjectLintCleansReportsAfterTruncation) {
    FakeDeveco fake("ProjectLintTruncation");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    const String lint = JoinPath(fake.Settings().cacheRoot, "lint");
    REQUIRE(WriteFile(JoinPath(lint, "keep.txt"), "existing"));
    JobManager jobs;
    fake.SetNodeRules(R"([{"match":"index.js","lintReport":"[]","lintFlood":true}])");
    const ToolResult failed = CallTool(CreateProjectLintTool(), ProjectArguments(project, "").Data(), &fake.Settings(), &jobs);
    CHECK(failed.IsError());
    CHECK(TextOf(failed).Contains("output was truncated"));
    fake.SetNodeRules(R"([{"match":"index.js","lintReport":"[]"}])");
    const ToolResult success = CallTool(CreateProjectLintTool(), ProjectArguments(project, "").Data(), &fake.Settings(), &jobs);
    CHECK(!success.IsError());
    Array<DirectoryEntry> entries;
    uint32_t error = 0;
    REQUIRE(ListDirectory(lint, entries, error));
    REQUIRE(entries.Count() == 1);
    CHECK_TEXT(entries[0].name.Data(), "keep.txt");
}

TEST_CASE(ProjectToolsNeedCache) {
    FakeDeveco fake("ProjectToolsNeedCache");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    fake.Settings().cacheRoot = String();
    fake.Settings().allowSystemDrive = false;

    JobManager jobs;
    const ToolResult result = CallTool(CreateProjectCleanTool(), ProjectArguments(project, "").Data(), &fake.Settings(), &jobs);
    CHECK(result.IsError());
    const String text = TextOf(result);
    CHECK(text.StartsWith(String("cacheRoot is not set")) || text.Contains(String("system drive")));
}

}  // namespace HarmonyMcp
