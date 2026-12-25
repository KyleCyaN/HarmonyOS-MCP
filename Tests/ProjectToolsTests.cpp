#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"

#include "Tools/ProjectTools.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"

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
