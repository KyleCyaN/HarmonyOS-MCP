#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

ToolDescription MakeToolDescription(const char* name, const char* title, const char* description, const char* inputSchemaText) {
    ToolDescription toolDescription;
    toolDescription.name = String(name);
    toolDescription.title = String(title);
    toolDescription.description = String(description);
    JsonValue schema;
    JsonParseError error;
    if (ParseJson(String(inputSchemaText), schema, error)) {
        // Only omitted targets may default to the sole available device or project.
        JsonValue* properties = schema.FindMutable("properties");
        if (properties != nullptr) {
            const char* targets[] = {"device", "project"};
            for (const char* target : targets) {
                JsonValue* field = properties->FindMutable(target);
                if (field != nullptr && field->GetText("type") == "string" && field->GetInteger("minLength") < 1) {
                    field->SetInteger("minLength", 1);
                }
            }
        }
        toolDescription.inputSchema = Move(schema);
    } else {
        toolDescription.inputSchema = JsonValue::NewObject();
    }
    return toolDescription;
}

String DeviceLockName(const String& serial) {
    return String("HarmonyMcp-Device-") + serial;
}

String EmulatorLockName(const String& name) {
    return String("HarmonyMcp-Emulator-") + name.ToLower();
}

JsonValue TextArrayToJson(const Array<String>& texts) {
    JsonValue array = JsonValue::NewArray();
    for (size_t i = 0; i < texts.Count(); ++i) {
        array.Push(JsonValue::FromText(texts[i]));
    }
    return array;
}

JsonValue JobToJson(const JobSnapshot& snapshot, bool includeResult) {
    JsonValue object = JsonValue::NewObject();
    object.SetText(String("jobId"), snapshot.identifier);
    object.SetText(String("title"), snapshot.title);
    object.SetText(String("state"), String(JobStateName(snapshot.state)));
    if (!snapshot.progress.IsEmpty()) {
        object.SetText(String("progress"), snapshot.progress);
    }
    object.SetInteger(String("elapsedSeconds"), static_cast<int64_t>(snapshot.elapsedMilliseconds / 1000));
    if (includeResult && !snapshot.result.IsNull()) {
        object.Set(String("result"), snapshot.result);
    }
    return object;
}

namespace {

// Acquire in the same order across processes. Long paths must fit a Windows object name.
String ProjectKey(const String& path) {
    uint64_t hash = 14695981039346656037ULL;
    const String lower = path.ToLower();
    for (size_t i = 0; i < lower.Length(); ++i) {
        hash ^= static_cast<unsigned char>(lower[i]);
        hash *= 1099511628211ULL;
    }
    return String::Format("HarmonyMcp-Project-%llu", static_cast<unsigned long long>(hash));
}

class ExclusiveTask : public JobTask {
public:
    ExclusiveTask(OwnedPointer<JobTask> work, const String& path, const String& serial)
        : task(Move(work)), project(path), device(serial) {}

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        OwnedPointer<SystemLock> projectLock;
        OwnedPointer<SystemLock> deviceLock;
        result = JsonValue::NewObject();
        if (!project.IsEmpty()) {
            projectLock.Reset(new SystemLock(ProjectKey(project)));
            if (projectLock->Lock(0, &cancellation) != LockOutcome::Locked) {
                result.SetText("problem", "Cannot reserve the project. Check running jobs before retrying.");
                return false;
            }
        }
        if (!device.IsEmpty()) {
            deviceLock.Reset(new SystemLock(DeviceLockName(device)));
            if (deviceLock->Lock(0, &cancellation) != LockOutcome::Locked) {
                result.SetText("problem", "Cannot reserve the device. Check running jobs before retrying.");
                return false;
            }
        }
        return !cancellation.IsSignaled() && task->Run(cancellation, progress, result);
    }
private:
    OwnedPointer<JobTask> task;
    String project;
    String device;
};

// A fresh tool owns no references to the request thread. The configuration outlives all jobs.
class DataTask : public JobTask {
public:
    DataTask(ToolFactory create, const JsonValue& input, const Configuration* settings)
        : factory(create), arguments(input), configuration(settings) {}

    bool Run(const Event& cancellation, JobProgress&, JsonValue& result) override {
        ToolContext context;
        context.configuration = configuration;
        context.cancellation = &cancellation;
        const OwnedPointer<Tool> tool = factory();
        const ToolResult answer = tool->Execute(arguments, context);
        if (answer.IsError()) {
            result = JsonValue::NewObject();
            result.SetText("problem", answer.Content().ItemAt(0).GetText("text"));
            return false;
        }
        const JsonValue json = answer.ToJson();
        const JsonValue* data = json.Find("structuredContent");
        if (data == nullptr) {
            result = JsonValue::NewObject();
            result.SetText("problem", "The command returned no structured result.");
            return false;
        }
        result = *data;
        return true;
    }
private:
    ToolFactory factory;
    JsonValue arguments;
    const Configuration* configuration;
};

class BackgroundTool : public Tool {
public:
    explicit BackgroundTool(ToolFactory create) : factory(create), description(create()->Describe()) {
        JsonValue wait = JsonValue::NewObject();
        wait.SetText("type", "integer");
        wait.SetInteger("minimum", 0);
        wait.SetInteger("maximum", 50);
        wait.SetText("description", "Return a jobId if still working after this many seconds. Set 0 to always return a jobId immediately. Default 45.");
        description.inputSchema.FindMutable("properties")->Set("waitSeconds", Move(wait));
        description.description.Append(" Long runs return a jobId for job_status.");
    }

    ToolDescription Describe() const override { return description; }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        return StartJob(context, description.title, OwnedPointer<JobTask>(new DataTask(factory, arguments, context.configuration)),
                        arguments.GetInteger("waitSeconds", 45), String(), String(), true);
    }
private:
    ToolFactory factory;
    ToolDescription description;
};

}  // namespace

OwnedPointer<Tool> WithBackgroundWait(ToolFactory factory) {
    return OwnedPointer<Tool>(new BackgroundTool(factory));
}

ToolResult StartJob(const ToolContext& context, const String& title, OwnedPointer<JobTask> task, int64_t waitSeconds,
                    const String& project, const String& device, bool directResult) {
    if (context.jobs == nullptr) {
        return ToolResult::Failure(String("Jobs are not available."));
    }
    if (task && (!project.IsEmpty() || !device.IsEmpty())) {
        task.Reset(new ExclusiveTask(Move(task), project, device));
    }
    const String identifier = context.jobs->Start(title, Move(task), context.cancellation);
    if (identifier.IsEmpty()) {
        return ToolResult::Failure(String("The job could not be started. Check the running job limit and cancellation state."));
    }
    JobSnapshot snapshot;
    const uint32_t waitMilliseconds = waitSeconds > 0 ? static_cast<uint32_t>(waitSeconds) * 1000 : 0;
    const bool found = context.jobs->Snapshot(identifier, snapshot, waitMilliseconds, context.cancellation);
    if (context.cancellation != nullptr && context.cancellation->IsSignaled()) {
        context.jobs->Cancel(identifier);
        return ToolResult::Failure("The operation was cancelled.");
    }
    if (!found) {
        return ToolResult::Failure(String("The job is not available any more."));
    }
    return JobStartResult(snapshot, waitSeconds, directResult);
}

namespace {

bool JobResponseFits(const JsonValue& data, size_t jpegBytes, size_t textLimit) {
    // Count both the escaped text and compact structured copy. Reserve room for the RPC envelope.
    constexpr size_t budget = 63 * 1024 * 1024;
    const String pretty = data.SerializeWithin(textLimit, true);
    if (pretty.IsEmpty() || jpegBytes >= budget || pretty.Length() > budget - jpegBytes) {
        return false;
    }
    if (pretty.Length() <= (budget - jpegBytes) / 3) {
        return true;
    }
    size_t room = budget - jpegBytes - pretty.Length();
    for (size_t i = 0; i < pretty.Length(); ++i) {
        if (pretty[i] == '"' || pretty[i] == '\\' || pretty[i] == '\n' || pretty[i] == '\r' || pretty[i] == '\t') {
            if (room == 0) {
                return false;
            }
            --room;
        }
    }
    return !data.SerializeWithin(room).IsEmpty();
}

JsonValue JobSummary(const JobSnapshot& snapshot) {
    JsonValue summary = JsonValue::NewObject();
    summary.SetText("jobId", snapshot.identifier);
    summary.SetText("state", JobStateName(snapshot.state));
    summary.SetBoolean("truncated", true);
    JsonValue result = JsonValue::NewObject();
    result.SetText("problem", LimitText(snapshot.result.GetText("problem", "Job report exceeds the response limit."), 1024));
    summary.Set("result", Move(result));
    return summary;
}

}  // namespace

JsonValue JobStatusData(const JobSnapshot& snapshot, size_t textLimit) {
    JsonValue data = JobToJson(snapshot, true);
    if (snapshot.state != JobState::Running && !JobResponseFits(data, snapshot.jpeg.Length(), textLimit)) {
        return JobSummary(snapshot);
    }
    return data;
}

ToolResult JobStartResult(const JobSnapshot& snapshot, int64_t waitSeconds, bool directResult, size_t textLimit) {
    if (directResult && waitSeconds > 0 && snapshot.state != JobState::Running) {
        if (snapshot.state == JobState::Succeeded) {
            if (!JobResponseFits(snapshot.result, 0, textLimit)) {
                return ToolResult::SuccessWithData(JobSummary(snapshot));
            }
            return ToolResult::SuccessWithData(snapshot.result);
        }
        return ToolResult::Failure(LimitText(snapshot.result.GetText("problem", "The operation was cancelled."), 65536));
    }
    JsonValue data = JobStatusData(snapshot, textLimit);
    if (snapshot.state == JobState::Running) {
        data.SetText(String("hint"), String("The job is still running. Read it with job_status and this jobId."));
        return ToolResult::SuccessWithData(data);
    }
    if (snapshot.state == JobState::Succeeded) {
        ToolResult answer = ToolResult::SuccessWithData(data);
        if (!snapshot.jpeg.IsEmpty() && !data.GetBoolean("truncated")) {
            answer.AddImage(snapshot.jpeg, "image/jpeg");
        }
        return answer;
    }
    ToolResult answer = ToolResult::Failure(data.SerializeWithin(32 * 1024 * 1024, true));
    answer.SetData(data);
    return answer;
}

bool PauseFor(const Event* cancellation, uint32_t milliseconds) {
    if (cancellation == nullptr) {
        Event pause;
        (void)pause.Wait(milliseconds);
        return true;
    }
    return !cancellation->Wait(milliseconds);
}

String LimitText(const String& text, size_t maximumBytes) {
    if (text.Length() <= maximumBytes) {
        return text;
    }
    // Step back to the start of a UTF-8 character.
    size_t end = maximumBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    return text.Substring(0, end) + String::Format("\n[%zu bytes cut]", text.Length() - end);
}

Array<String> SplitWords(const String& text) {
    Array<String> words;
    const size_t length = text.Length();
    size_t start = 0;
    for (size_t i = 0; i <= length; ++i) {
        const bool atEnd = i == length;
        const char character = atEnd ? '\0' : text[i];
        if (atEnd || character == ' ' || character == '\t') {
            if (i > start) {
                words.Push(text.Substring(start, i - start));
            }
            start = i + 1;
        }
    }
    return words;
}

}  // namespace HarmonyMcp
