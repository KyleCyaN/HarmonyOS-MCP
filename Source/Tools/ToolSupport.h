#pragma once

#include "App/JobManager.h"
#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Core/SystemLock.h"
#include "Core/Thread.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

// All flags of the result are false; the caller sets the ones that apply.
ToolDescription MakeToolDescription(const char* name, const char* title, const char* description, const char* inputSchemaText);
String DeviceLockName(const String& serial);
String EmulatorLockName(const String& name);
JsonValue TextArrayToJson(const Array<String>& texts);
JsonValue JobToJson(const JobSnapshot& snapshot, bool includeResult);
JsonValue JobStatusData(const JobSnapshot& snapshot, size_t textLimit = 32 * 1024 * 1024);
ToolResult JobStartResult(const JobSnapshot& snapshot, int64_t waitSeconds, bool directResult,
                          size_t textLimit = 32 * 1024 * 1024);
// Starts a job and waits up to waitSeconds for its end. The answer has the members jobId, title, state, elapsedSeconds and result.
// A zero wait always returns a job envelope, even for directResult tools that already finished.
// An unfinished job is a success with the state "running"; a failed job is an error.
ToolResult StartJob(const ToolContext& context, const String& title, OwnedPointer<JobTask> task, int64_t waitSeconds,
                    const String& project = String(), const String& device = String(), bool directResult = false);
// For synchronous data-only tools whose external commands can exceed an MCP client's timeout.
using ToolFactory = OwnedPointer<Tool> (*)();
OwnedPointer<Tool> WithBackgroundWait(ToolFactory factory);
// Waits. False when cancellation (may be nullptr) was signaled.
bool PauseFor(const Event* cancellation, uint32_t milliseconds);
// Cuts a long text at a character boundary and appends "\n[N bytes cut]".
String LimitText(const String& text, size_t maximumBytes);
Array<String> SplitWords(const String& text);             // parts between spaces and tabs, without empty parts

}  // namespace HarmonyMcp
