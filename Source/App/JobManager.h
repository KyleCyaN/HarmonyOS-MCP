#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

enum class JobState { Running, Succeeded, Failed, Cancelled };

const char* JobStateName(JobState state) noexcept;      // "running", "succeeded", "failed", "cancelled"

class JobProgress {                                     // thread safe
public:
    void Report(const String& text);
    String Latest() const;
private:
    mutable Mutex mutex;
    String latest;
};

class JobTask {
public:
    virtual ~JobTask() = default;
    // Runs on its own thread. Returns true on success. Must return soon after cancellation is signaled.
    virtual bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) = 0;
};

struct JobSnapshot {
    String identifier;
    String title;
    JobState state = JobState::Running;
    String progress;
    JsonValue result;                                   // null while running
    uint64_t elapsedMilliseconds = 0;
};

class JobManager {
public:
    explicit JobManager(size_t finishedJobLimit = 50);
    JobManager(const JobManager&) = delete;
    JobManager& operator=(const JobManager&) = delete;
    ~JobManager();                                      // cancels every job and waits for it
    String Start(const String& title, OwnedPointer<JobTask> task);   // identifier, empty when the job cannot start
    bool Snapshot(const String& identifier, JobSnapshot& snapshot) const;
    Array<JobSnapshot> List() const;                    // oldest first
    bool Cancel(const String& identifier);              // true when the job was running
    void CancelAll();
    // True when the job has finished in time. False for an unknown job, a timeout or a signaled cancellation (may be nullptr).
    bool WaitForFinish(const String& identifier, uint32_t timeoutMilliseconds, const Event* cancellation) const;
private:
    struct JobRecord;
    static void RunJob(void* rawRecord);
    JobRecord* FindRecord(const String& identifier) const noexcept;  // the caller holds the mutex
    static void FillSnapshot(const JobRecord& record, JobSnapshot& snapshot);
    void RemoveOldJobs();                               // the caller holds the mutex
    mutable Mutex mutex;
    Array<OwnedPointer<JobRecord>> records;
    size_t finishedLimit;
    uint64_t nextNumber;
    bool shuttingDown;
};

}  // namespace HarmonyMcp
