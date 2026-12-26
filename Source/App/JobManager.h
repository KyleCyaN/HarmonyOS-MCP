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
    void SetJpeg(String base64);
    String Jpeg() const;
private:
    mutable Mutex mutex;
    String latest;
    String jpeg;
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
    String jpeg;                                       // optional attachment, omitted from List()
    uint64_t elapsedMilliseconds = 0;
};

class JobManager {
public:
    explicit JobManager(size_t finishedJobLimit = 50, size_t runningJobLimit = 4);
    JobManager(const JobManager&) = delete;
    JobManager& operator=(const JobManager&) = delete;
    ~JobManager();                                      // cancels every job and waits for it
    String Start(const String& title, OwnedPointer<JobTask> task, const Event* request = nullptr);
    // The server releases the association at response commitment, or cancels before that.
    void ReleaseRequest(const Event& request, bool cancel);
    // Wait and copy under one retention guard. A timeout still yields the current snapshot.
    bool Snapshot(const String& identifier, JobSnapshot& snapshot, uint32_t timeoutMilliseconds = 0,
                  const Event* cancellation = nullptr) const;
    // An already cancelled caller cannot change the target job. False if the request was withdrawn or the job is unknown.
    bool CancelAndSnapshot(const String& identifier, JobSnapshot& snapshot, bool& wasRunning,
                           uint32_t timeoutMilliseconds, const Event* cancellation);
    Array<JobSnapshot> List() const;                    // oldest first, omits result payloads
    bool Cancel(const String& identifier);              // true when the job was running
    void CancelAll();
    // True when the job has finished in time. False for an unknown job, a timeout or a signaled cancellation (may be nullptr).
    bool WaitForFinish(const String& identifier, uint32_t timeoutMilliseconds, const Event* cancellation) const;
private:
    struct JobRecord;
    enum class WaitOutcome { Unknown, AlreadyFinished, Finished, Interrupted, Withdrawn };
    WaitOutcome WaitForRecord(const String& identifier, uint32_t timeoutMilliseconds, const Event* cancellation,
                              JobSnapshot* snapshot, bool cancelJob) const;
    static void RunJob(void* rawRecord);
    JobRecord* FindRecord(const String& identifier) const noexcept;  // the caller holds the mutex
    static void FillSnapshot(const JobRecord& record, JobSnapshot& snapshot, bool includeResult);
    void RemoveOldJobs();                               // the caller holds the mutex
    mutable Mutex mutex;
    Array<OwnedPointer<JobRecord>> records;
    size_t finishedLimit;
    size_t runningLimit;
    uint64_t nextNumber;
    uint64_t nextCompletion = 1;
    bool shuttingDown;
};

}  // namespace HarmonyMcp
