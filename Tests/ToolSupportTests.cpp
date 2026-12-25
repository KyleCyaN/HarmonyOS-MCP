#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/JobStatusTool.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

class NumberTask : public JobTask {
public:
    explicit NumberTask(bool succeeds) : successful(succeeds) {}

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)cancellation;
        (void)progress;
        result = JsonValue::NewObject();
        result.SetInteger(String("value"), 7);
        return successful;
    }

private:
    bool successful;
};

class SlowTask : public JobTask {
public:
    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)progress;
        (void)result;
        cancellation.Wait(20000);
        return false;
    }
};

OwnedPointer<JobTask> MakeNumberTask(bool succeeds) {
    return OwnedPointer<JobTask>(new NumberTask(succeeds));
}

OwnedPointer<JobTask> MakeSlowTask() {
    return OwnedPointer<JobTask>(new SlowTask());
}

bool StartsWithText(const String& text, const char* prefix) {
    return text.StartsWith(String(prefix));
}

}  // namespace

TEST_CASE(SupportDescription) {
    const ToolDescription description = MakeToolDescription("a_b", "T", "D", "{\"type\":\"object\"}");
    CHECK_TEXT(description.name.Data(), "a_b");
    CHECK_TEXT(description.title.Data(), "T");
    CHECK_TEXT(description.description.Data(), "D");
    CHECK_TEXT(description.inputSchema.Serialize().Data(), "{\"type\":\"object\"}");
    CHECK(!description.readOnly);
    CHECK(!description.destructive);
    CHECK(!description.idempotent);
    CHECK(!description.openWorld);

    const ToolDescription invalidDescription = MakeToolDescription("a_b", "T", "D", "{");
    CHECK_TEXT(invalidDescription.inputSchema.Serialize().Data(), "{}");
}

TEST_CASE(SupportStartJob) {
    JobManager manager;
    ToolContext context;
    context.jobs = &manager;

    const ToolResult successResult = StartJob(context, String("done"), MakeNumberTask(true), 5);
    CHECK(!successResult.IsError());
    const JsonValue successData = DataOf(successResult);
    CHECK_TEXT(successData.GetText(String("state")).Data(), "succeeded");
    const JsonValue* jobResult = successData.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->Serialize().Data(), "{\"value\":7}");

    const ToolResult failedResult = StartJob(context, String("fails"), MakeNumberTask(false), 5);
    CHECK(failedResult.IsError());
    const JsonValue failedData = DataOf(failedResult);
    CHECK_TEXT(failedData.GetText(String("state")).Data(), "failed");

    const ToolResult runningResult = StartJob(context, String("slow"), MakeSlowTask(), 0);
    CHECK(!runningResult.IsError());
    const JsonValue runningData = DataOf(runningResult);
    CHECK_TEXT(runningData.GetText(String("state")).Data(), "running");
    CHECK(!runningData.GetText(String("hint")).IsEmpty());
    manager.CancelAll();

    ToolContext noJobsContext;
    const ToolResult noJobsResult = StartJob(noJobsContext, String("none"), MakeNumberTask(true), 0);
    CHECK(noJobsResult.IsError());
    CHECK_TEXT(TextOf(noJobsResult).Data(), "Jobs are not available.");
}

TEST_CASE(SupportLimitText) {
    CHECK_TEXT(LimitText(String("abc"), 3).Data(), "abc");
    CHECK_TEXT(LimitText(String("abcdef"), 4).Data(), "abcd\n[2 bytes cut]");
    CHECK_TEXT(LimitText(String("a\xE4\xB8\xAD"), 2).Data(), "a\n[3 bytes cut]");
}

TEST_CASE(SupportSplitWords) {
    const Array<String> words = SplitWords(String("  a \t bc  "));
    REQUIRE(words.Count() == 2);
    CHECK_TEXT(words[0].Data(), "a");
    CHECK_TEXT(words[1].Data(), "bc");
    CHECK_INTEGER(SplitWords(String("")).Count(), 0);
}

TEST_CASE(SupportPause) {
    CHECK(PauseFor(nullptr, 1));
    Event cancellation;
    cancellation.Signal();
    CHECK(!PauseFor(&cancellation, 1));
}

TEST_CASE(SupportOpenProject) {
    FakeDeveco fake("SupportOpenProject");
    REQUIRE(fake.IsReady());
    const String directory = CreateSampleProject(fake, "One");
    REQUIRE(!directory.IsEmpty());

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), directory);
    ProjectModel project;
    String problem;
    CHECK(OpenProject(arguments, fake.Settings(), false, project, problem));
    CHECK_TEXT(project.bundleName.Data(), "com.example.sample");
    CHECK_INTEGER(project.modules.Count(), 1);

    JsonValue emptyArguments = JsonValue::NewObject();
    ProjectModel rootProject;
    String rootProblem;
    CHECK(!OpenProject(emptyArguments, fake.Settings(), false, rootProject, rootProblem));
    CHECK(!rootProblem.IsEmpty());

    fake.Settings().projectRoots.Clear();
    Configuration withoutRoots = fake.Settings();
    withoutRoots.projectRoots.Clear();
    ProjectModel noRootProject;
    String noRootProblem;
    CHECK(!OpenProject(emptyArguments, withoutRoots, false, noRootProject, noRootProblem));
    CHECK_TEXT(noRootProblem.Data(), "The parameter project is required: the absolute path of the project directory.");

    JsonValue systemArguments = JsonValue::NewObject();
    systemArguments.SetText(String("project"), String("C:\\Windows"));
    ProjectModel systemProject;
    String systemProblem;
    CHECK(!OpenProject(systemArguments, fake.Settings(), false, systemProject, systemProblem));
    CHECK(systemProblem.Contains(String("outside of the allowed project directories")));
}

TEST_CASE(SupportPrepareEnvironment) {
    FakeDeveco fake("SupportPrepareEnvironment");
    REQUIRE(fake.IsReady());
    const String cacheRoot = fake.Settings().cacheRoot;
    String problem;
    CHECK(PrepareBuildEnvironment(fake.Settings(), problem));
    CHECK(DirectoryExists(JoinPath(cacheRoot, String("home"))));

    Configuration noCache = fake.Settings();
    noCache.cacheRoot.Clear();
    noCache.allowSystemDrive = false;
    String noCacheProblem;
    CHECK(!PrepareBuildEnvironment(noCache, noCacheProblem));
    CHECK(StartsWithText(noCacheProblem, "cacheRoot is not set"));

    Configuration noDeveco = fake.Settings();
    noDeveco.devecoHome.Clear();
    String noDevecoProblem;
    CHECK(!PrepareBuildEnvironment(noDeveco, noDevecoProblem));
    CHECK(StartsWithText(noDevecoProblem, "DevEco Studio was not found"));
}

TEST_CASE(SupportSchemaCheck) {
    const ToolResult result = CallTool(CreateJobStatusTool(), "{\"nope\":1}", nullptr, nullptr);
    CHECK(result.IsError());
    CHECK(StartsWithText(TextOf(result), "schema: "));
}

}  // namespace HarmonyMcp
