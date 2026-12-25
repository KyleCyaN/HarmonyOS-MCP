#include "TestFramework.h"

#include "App/JobManager.h"
#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Mcp/Tool.h"
#include "Tools/JobStatusTool.h"

namespace HarmonyMcp {

namespace {

class FinishedTask : public JobTask {
public:
    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)cancellation;
        progress.Report(String("done"));
        result = JsonValue::NewObject();
        result.SetInteger(String("value"), 7);
        return true;
    }
};

class CancellableTask : public JobTask {
public:
    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)progress;
        (void)result;
        cancellation.Wait(10000);
        return false;
    }
};

OwnedPointer<JobTask> MakeFinishedTask() {
    return OwnedPointer<JobTask>(new FinishedTask());
}

OwnedPointer<JobTask> MakeCancellableTask() {
    return OwnedPointer<JobTask>(new CancellableTask());
}

ToolResult RunTool(JobManager& manager, const char* argumentsText) {
    JsonValue arguments;
    JsonParseError error;
    ParseJson(String(argumentsText), arguments, error);
    ToolContext context;
    context.jobs = &manager;
    OwnedPointer<Tool> tool = CreateJobStatusTool();
    return tool->Execute(arguments, context);
}

JsonValue DataOf(const ToolResult& toolResult) {
    const JsonValue json = toolResult.ToJson();
    const JsonValue* structured = json.Find(String("structuredContent"));
    if (structured == nullptr) {
        return JsonValue();
    }
    return *structured;
}

String TextOf(const ToolResult& toolResult) {
    return toolResult.Content().ItemAt(0).GetText(String("text"));
}

}  // namespace

TEST_CASE(JobStatusSchemaIsValid) {
    OwnedPointer<Tool> tool = CreateJobStatusTool();
    const ToolDescription description = tool->Describe();
    CHECK_TEXT(description.name.Data(), "job_status");
    CHECK(description.inputSchema.IsObject());
    const JsonValue* properties = description.inputSchema.Find(String("properties"));
    REQUIRE(properties != nullptr);
    CHECK_INTEGER(properties->Count(), 3u);
}

TEST_CASE(JobStatusGet) {
    JobManager manager;
    const String identifier = manager.Start(String("build"), MakeFinishedTask());
    REQUIRE(manager.WaitForFinish(identifier, 5000, nullptr));
    const ToolResult result = RunTool(manager, "{\"jobId\":\"job-1\",\"waitSeconds\":5}");
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("jobId")).Data(), "job-1");
    CHECK_TEXT(data.GetText(String("title")).Data(), "build");
    CHECK_TEXT(data.GetText(String("state")).Data(), "succeeded");
    CHECK_TEXT(data.GetText(String("progress")).Data(), "done");
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->Serialize().Data(), "{\"value\":7}");
}

TEST_CASE(JobStatusList) {
    JobManager manager;
    const String firstIdentifier = manager.Start(String("build"), MakeFinishedTask());
    REQUIRE(manager.WaitForFinish(firstIdentifier, 5000, nullptr));
    const String secondIdentifier = manager.Start(String("test"), MakeFinishedTask());
    REQUIRE(manager.WaitForFinish(secondIdentifier, 5000, nullptr));
    const ToolResult result = RunTool(manager, "{}");
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* jobs = data.Find(String("jobs"));
    REQUIRE(jobs != nullptr);
    REQUIRE(jobs->Count() == 2);
    const JsonValue& first = jobs->ItemAt(0);
    CHECK_TEXT(first.GetText(String("jobId")).Data(), "job-1");
    CHECK(first.Find(String("result")) == nullptr);
}

TEST_CASE(JobStatusListEmpty) {
    JobManager manager;
    const ToolResult result = RunTool(manager, "{}");
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.Serialize().Data(), "{\"jobs\":[]}");
}

TEST_CASE(JobStatusCancel) {
    JobManager manager;
    const String identifier = manager.Start(String("download"), MakeCancellableTask());
    CHECK(!identifier.IsEmpty());
    const ToolResult firstResult = RunTool(manager, "{\"action\":\"cancel\",\"jobId\":\"job-1\"}");
    CHECK(!firstResult.IsError());
    const JsonValue data = DataOf(firstResult);
    CHECK_TEXT(data.GetText(String("state")).Data(), "cancelled");
    const ToolResult secondResult = RunTool(manager, "{\"action\":\"cancel\",\"jobId\":\"job-1\"}");
    CHECK(secondResult.IsError());
    CHECK_TEXT(TextOf(secondResult).Data(), "Job job-1 is not running; its state is cancelled.");
}

TEST_CASE(JobStatusErrors) {
    JobManager manager;
    const ToolResult unknownResult = RunTool(manager, "{\"jobId\":\"job-9\"}");
    CHECK(unknownResult.IsError());
    CHECK_TEXT(TextOf(unknownResult).Data(), "Unknown job: job-9. Use the action list to see all jobs.");
    const ToolResult missingIdentifierResult = RunTool(manager, "{\"action\":\"get\"}");
    CHECK(missingIdentifierResult.IsError());
    CHECK_TEXT(TextOf(missingIdentifierResult).Data(), "jobId is required for the action get.");

    JsonValue arguments;
    JsonParseError error;
    ParseJson(String("{}"), arguments, error);
    ToolContext context;
    OwnedPointer<Tool> tool = CreateJobStatusTool();
    const ToolResult noJobsResult = tool->Execute(arguments, context);
    CHECK_TEXT(TextOf(noJobsResult).Data(), "Jobs are not available.");
}

}  // namespace HarmonyMcp
