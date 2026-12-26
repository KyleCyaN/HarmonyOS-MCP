#pragma once

#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

enum class ProcessStatus { Completed, TimedOut, Cancelled, StartFailed };

struct EnvironmentEntry {
    String name;
    String value;
};

struct ProcessRequest {
    String program;                               // absolute path of an .exe
    Array<String> arguments;                      // without the program itself
    String workingDirectory;                      // empty: inherit
    Array<EnvironmentEntry> environment;          // added to or replacing the inherited variables
    uint32_t timeoutMilliseconds = 60000;         // 0 means no limit
    size_t maximumOutputBytes = 16 * 1024 * 1024; // per stream; the rest is read and dropped
    void* cancelEvent = nullptr;                  // optional event handle
    // Explicit local IPC handles. The caller owns these through RunProcess.
    // Only the managed child gets them, never a detached process.
    Array<void*> inheritedHandles;
    bool keepChildrenAlive = false;               // true: grandchildren survive after the program ends (hdc server)
};

struct ProcessResult {
    ProcessStatus status = ProcessStatus::StartFailed;
    uint32_t exitCode = 0;                        // valid for Completed
    uint32_t systemError = 0;                     // GetLastError value for StartFailed
    String output;
    String errorOutput;
    bool outputTruncated = false;
    uint64_t elapsedMilliseconds = 0;
    bool started = false; // True only after the child's initial thread was resumed.
};

ProcessResult RunProcess(const ProcessRequest& request);

struct DetachedResult {
    bool started = false;
    uint32_t systemError = 0;                     // GetLastError value when not started
    uint32_t processIdentifier = 0;
    bool exitedEarly = false;                     // the program ended while it was observed
    uint32_t exitCode = 0;                        // valid when exitedEarly
};

// Starts a program that keeps running after this process ends. Its output is discarded.
// Watches it for observeMilliseconds, or until request.cancelEvent is signaled, and never ends it.
// timeoutMilliseconds, maximumOutputBytes and keepChildrenAlive of the request are ignored.
DetachedResult StartDetachedProcess(const ProcessRequest& request, uint32_t observeMilliseconds);
String BuildCommandLine(const String& program, const Array<String>& arguments);
String DescribeSystemError(uint32_t systemError); // FormatMessageW text as UTF-8, trimmed; "error <n>" when unknown

}  // namespace HarmonyMcp
