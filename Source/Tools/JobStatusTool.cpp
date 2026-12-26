#include "Tools/JobStatusTool.h"

#include "App/JobManager.h"
#include "Core/Json.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"action\":{\"type\":\"string\",\"enum\":[\"get\",\"list\",\"cancel\"],\"description\":\"get reads one job, list shows all jobs, cancel stops a running job. Default: get when jobId is given, otherwise list.\"},"
    "\"jobId\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Identifier returned by the tool that started the job, for example job-1.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Only for get: wait up to this many seconds until the job has finished. Default 0.\"}"
    "},\"additionalProperties\":false}";

ToolResult UnknownJob(const String& identifier) {
    return ToolResult::Failure(String::Format("Unknown job: %s. Use the action list to see all jobs.", identifier.Data()));
}

class JobStatusTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description;
        description.name = String("job_status");
        description.title = String("Job status");
        description.description = String("Reads, lists or cancels long running jobs such as builds, tests and downloads. Tools that start a job return its jobId.");
        JsonValue schema;
        JsonParseError error;
        ParseJson(String(inputSchemaText), schema, error);
        description.inputSchema = Move(schema);
        description.readOnly = false;
        description.destructive = true; // cancel interrupts work, including installs and builds
        description.idempotent = false;
        description.openWorld = false;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.jobs == nullptr) {
            return ToolResult::Failure(String("Jobs are not available."));
        }
        const String identifier = arguments.GetText(String("jobId"));
        String action = arguments.GetText(String("action"));
        if (action.IsEmpty()) {
            action = identifier.IsEmpty() ? String("list") : String("get");
        }
        if (action == String("list")) {
            JsonValue jobs = JsonValue::NewArray();
            const Array<JobSnapshot> snapshots = context.jobs->List();
            for (size_t i = 0; i < snapshots.Count(); ++i) {
                jobs.Push(JobToJson(snapshots[i], false));
            }
            JsonValue object = JsonValue::NewObject();
            object.Set(String("jobs"), Move(jobs));
            return ToolResult::SuccessWithData(object);
        }
        if (action != String("get") && action != String("cancel")) {
            return ToolResult::Failure(String::Format("Unknown action: %s. Use get, list or cancel.", action.Data()));
        }
        if (identifier.IsEmpty()) {
            return ToolResult::Failure(String::Format("jobId is required for the action %s.", action.Data()));
        }
        if (action == String("get")) {
            const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), 0);
            JobSnapshot snapshot;
            const uint32_t waitMilliseconds = waitSeconds > 0 ? static_cast<uint32_t>(waitSeconds) * 1000 : 0;
            if (!context.jobs->Snapshot(identifier, snapshot, waitMilliseconds, context.cancellation)) {
                return UnknownJob(identifier);
            }
            const JsonValue data = JobStatusData(snapshot);
            ToolResult answer = ToolResult::SuccessWithData(data);
            if (!snapshot.jpeg.IsEmpty() && !data.GetBoolean("truncated")) {
                answer.AddImage(snapshot.jpeg, "image/jpeg");
            }
            return answer;
        }
        JobSnapshot snapshot;
        bool wasRunning = false;
        if (!context.jobs->CancelAndSnapshot(identifier, snapshot, wasRunning, 5000, context.cancellation)) {
            if (context.cancellation && context.cancellation->IsSignaled()) {
                return ToolResult::Failure("The cancellation request was withdrawn.");
            }
            return UnknownJob(identifier);
        }
        if (!wasRunning) {
            return ToolResult::Failure(String::Format("Job %s is not running; its state is %s.", identifier.Data(), JobStateName(snapshot.state)));
        }
        return ToolResult::SuccessWithData(JobStatusData(snapshot));
    }
};

}  // namespace

OwnedPointer<Tool> CreateJobStatusTool() {
    return OwnedPointer<Tool>(new JobStatusTool());
}

}  // namespace HarmonyMcp
