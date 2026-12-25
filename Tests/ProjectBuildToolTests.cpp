#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "FakeDeveco.h"
#include "Mcp/Tool.h"
#include "ToolTestSupport.h"
#include "Tools/ProjectBuildTool.h"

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

void PrepareSampleLayout(const String& directory) {
    MakeDirectory(JoinPath(directory, String("oh_modules")));
    MakeFile(JoinPath(directory, String("entry\\build\\default\\outputs\\default\\entry-default-unsigned.hap")));
}

}  // namespace

TEST_CASE(BuildArgumentsHap) {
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
    fake.SetNodeRules("[{\"match\":\"assembleHap\",\"output\":\"> hvigor BUILD SUCCESSFUL in 20 s 87 ms\"}]");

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
    CHECK_INTEGER(artifacts->Count(), 1);
    CHECK_INTEGER(fake.NodeCalls().Count(), 1);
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
