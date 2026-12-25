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
        toolDescription.inputSchema = Move(schema);
    } else {
        toolDescription.inputSchema = JsonValue::NewObject();
    }
    return toolDescription;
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

ToolResult StartJob(const ToolContext& context, const String& title, OwnedPointer<JobTask> task, int64_t waitSeconds) {
    if (context.jobs == nullptr) {
        return ToolResult::Failure(String("Jobs are not available."));
    }
    const String identifier = context.jobs->Start(title, Move(task));
    if (identifier.IsEmpty()) {
        return ToolResult::Failure(String("The job could not be started."));
    }
    if (waitSeconds > 0) {
        (void)context.jobs->WaitForFinish(identifier, static_cast<uint32_t>(waitSeconds) * 1000, context.cancellation);
    }
    JobSnapshot snapshot;
    if (!context.jobs->Snapshot(identifier, snapshot)) {
        return ToolResult::Failure(String("The job is not available any more."));
    }
    JsonValue data = JobToJson(snapshot, true);
    if (snapshot.state == JobState::Running) {
        data.SetText(String("hint"), String("The job is still running. Read it with job_status and this jobId."));
        return ToolResult::SuccessWithData(data);
    }
    if (snapshot.state == JobState::Succeeded) {
        return ToolResult::SuccessWithData(data);
    }
    ToolResult answer = ToolResult::Failure(data.SerializePretty());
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
