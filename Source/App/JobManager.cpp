#include "App/JobManager.h"

#include <windows.h>

namespace HarmonyMcp {

struct JobManager::JobRecord {
    JobManager* manager = nullptr;
    String identifier;
    String title;
    OwnedPointer<JobTask> task;
    JobProgress progress;
    JsonValue result;                 // result through pendingRequest are guarded by JobManager::mutex
    JobState state = JobState::Running;
    uint64_t startTick = 0;
    uint64_t endTick = 0;
    uint64_t completionOrder = 0;     // several jobs can finish in one clock tick
    size_t waiterCount = 0;
    bool cancelRequested = false;
    const Event* pendingRequest = nullptr; // identity only, guarded by mutex
    Event cancellation;
    Event finished;
    Thread thread;                    // last member: destroyed (joined) first

    bool CanEvict() const {
        return state != JobState::Running && pendingRequest == nullptr && waiterCount == 0;
    }
};

const char* JobStateName(JobState state) noexcept {
    switch (state) {
        case JobState::Running:
            return "running";
        case JobState::Succeeded:
            return "succeeded";
        case JobState::Failed:
            return "failed";
        case JobState::Cancelled:
            return "cancelled";
    }
    return "running";
}

void JobProgress::Report(const String& text) {
    MutexLock lock(mutex);
    latest = text;
}

void JobProgress::SetJpeg(String base64) {
    MutexLock lock(mutex);
    jpeg = Move(base64);
}

String JobProgress::Jpeg() const {
    MutexLock lock(mutex);
    return jpeg;
}

String JobProgress::Latest() const {
    MutexLock lock(mutex);
    return latest;
}

JobManager::JobManager(size_t finishedJobLimit, size_t runningJobLimit)
    : finishedLimit(finishedJobLimit), runningLimit(runningJobLimit), nextNumber(1), shuttingDown(false) {
}

JobManager::~JobManager() {
    {
        MutexLock lock(mutex);
        shuttingDown = true;
        for (size_t i = 0; i < records.Count(); ++i) {
            JobRecord* record = records[i].Get();
            if (record->state == JobState::Running) {
                record->cancelRequested = true;
                record->cancellation.Signal();
            }
        }
    }
    // Joins every thread; no lock may be held here.
    records.Clear();
}

String JobManager::Start(const String& title, OwnedPointer<JobTask> task, const Event* request) {
    if (!task) {
        return String();
    }
    MutexLock lock(mutex);
    size_t running = 0;
    for (const auto& existing : records) {
        if (existing->state == JobState::Running) {
            ++running;
        }
    }
    if (shuttingDown || running >= runningLimit || (request != nullptr && request->IsSignaled())) {
        return String();
    }
    RemoveOldJobs();
    JobRecord* record = new JobRecord();
    record->manager = this;
    record->pendingRequest = request;
    record->identifier = String("job-") + String::FromInteger(static_cast<int64_t>(nextNumber));
    record->title = title;
    record->task = Move(task);
    record->startTick = GetTickCount64();
    ++nextNumber;
    if (!record->thread.Start(RunJob, record)) {
        delete record;
        return String();
    }
    String identifier = record->identifier;
    records.Push(OwnedPointer<JobRecord>(record));
    return identifier;
}

void JobManager::ReleaseRequest(const Event& request, bool cancel) {
    MutexLock lock(mutex);
    for (const auto& item : records) {
        if (item->pendingRequest == &request) {
            item->pendingRequest = nullptr;
            if (cancel && item->state == JobState::Running) {
                item->cancelRequested = true;
                item->cancellation.Signal();
            }
        }
    }
}

void JobManager::RunJob(void* rawRecord) {
    JobRecord* record = static_cast<JobRecord*>(rawRecord);
    JsonValue result;
    const bool succeeded = !record->cancellation.IsSignaled() && record->task->Run(record->cancellation, record->progress, result);
    record->task.Reset();
    {
        MutexLock lock(record->manager->mutex);
        record->result = Move(result);
        record->endTick = GetTickCount64();
        record->completionOrder = record->manager->nextCompletion++;
        if (succeeded) {
            record->state = JobState::Succeeded;
        } else if (record->cancelRequested) {
            record->state = JobState::Cancelled;
        } else {
            record->state = JobState::Failed;
        }
    }
    record->finished.Signal();
}

JobManager::JobRecord* JobManager::FindRecord(const String& identifier) const noexcept {
    for (size_t i = 0; i < records.Count(); ++i) {
        if (records[i]->identifier == identifier) {
            return records[i].Get();
        }
    }
    return nullptr;
}

void JobManager::FillSnapshot(const JobRecord& record, JobSnapshot& snapshot, bool includeResult) {
    snapshot.identifier = record.identifier;
    snapshot.title = record.title;
    snapshot.state = record.state;
    snapshot.progress = record.progress.Latest();
    if (includeResult) {
        snapshot.result = record.result;
        snapshot.jpeg = record.state == JobState::Succeeded ? record.progress.Jpeg() : String();
    }
    if (record.state == JobState::Running) {
        snapshot.elapsedMilliseconds = GetTickCount64() - record.startTick;
    } else {
        snapshot.elapsedMilliseconds = record.endTick - record.startTick;
    }
}

bool JobManager::Snapshot(const String& identifier, JobSnapshot& snapshot, uint32_t timeoutMilliseconds,
                          const Event* cancellation) const {
    return WaitForRecord(identifier, timeoutMilliseconds, cancellation, &snapshot, false) != WaitOutcome::Unknown;
}

bool JobManager::CancelAndSnapshot(const String& identifier, JobSnapshot& snapshot, bool& wasRunning,
                                   uint32_t timeoutMilliseconds, const Event* cancellation) {
    const WaitOutcome outcome = WaitForRecord(identifier, timeoutMilliseconds, cancellation, &snapshot, true);
    wasRunning = outcome == WaitOutcome::Finished || outcome == WaitOutcome::Interrupted;
    return outcome != WaitOutcome::Unknown && outcome != WaitOutcome::Withdrawn;
}

Array<JobSnapshot> JobManager::List() const {
    MutexLock lock(mutex);
    Array<JobSnapshot> snapshots;
    snapshots.Reserve(records.Count());
    for (size_t i = 0; i < records.Count(); ++i) {
        JobSnapshot snapshot;
        FillSnapshot(*records[i], snapshot, false);
        snapshots.Push(Move(snapshot));
    }
    return snapshots;
}

bool JobManager::Cancel(const String& identifier) {
    MutexLock lock(mutex);
    JobRecord* record = FindRecord(identifier);
    if (record == nullptr || record->state != JobState::Running) {
        return false;
    }
    record->cancelRequested = true;
    record->cancellation.Signal();
    return true;
}

void JobManager::CancelAll() {
    MutexLock lock(mutex);
    for (size_t i = 0; i < records.Count(); ++i) {
        JobRecord* record = records[i].Get();
        if (record->state == JobState::Running) {
            record->cancelRequested = true;
            record->cancellation.Signal();
        }
    }
}

bool JobManager::WaitForFinish(const String& identifier, uint32_t timeoutMilliseconds, const Event* cancellation) const {
    const WaitOutcome outcome = WaitForRecord(identifier, timeoutMilliseconds, cancellation, nullptr, false);
    return outcome == WaitOutcome::AlreadyFinished || outcome == WaitOutcome::Finished;
}

JobManager::WaitOutcome JobManager::WaitForRecord(const String& identifier, uint32_t timeoutMilliseconds, const Event* cancellation,
                                                  JobSnapshot* snapshot, bool cancelJob) const {
    JobRecord* record = nullptr;
    {
        MutexLock lock(mutex);
        record = FindRecord(identifier);
        if (record == nullptr) {
            return WaitOutcome::Unknown;
        }
        const bool running = record->state == JobState::Running;
        if (cancelJob && cancellation && cancellation->IsSignaled()) {
            return WaitOutcome::Withdrawn;
        }
        if (running && cancelJob) {
            record->cancelRequested = true;
            record->cancellation.Signal();
        }
        if (!running || timeoutMilliseconds == 0) {
            if (snapshot != nullptr) {
                FillSnapshot(*record, *snapshot, true);
            }
            return running ? WaitOutcome::Interrupted : WaitOutcome::AlreadyFinished;
        }
        ++record->waiterCount;
    }
    // waiterCount keeps the record and its event alive until the result is copied.
    HANDLE handles[2] = {static_cast<HANDLE>(record->finished.Handle()), nullptr};
    DWORD handleCount = 1;
    if (cancellation != nullptr) {
        handles[handleCount] = static_cast<HANDLE>(cancellation->Handle());
        ++handleCount;
    }
    const DWORD waitResult = WaitForMultipleObjects(handleCount, handles, FALSE, timeoutMilliseconds);
    MutexLock lock(mutex);
    if (snapshot != nullptr) {
        FillSnapshot(*record, *snapshot, true);
    }
    --record->waiterCount;
    return waitResult == WAIT_OBJECT_0 ? WaitOutcome::Finished : WaitOutcome::Interrupted;
}

void JobManager::RemoveOldJobs() {
    size_t finishedCount = 0;
    for (size_t i = 0; i < records.Count(); ++i) {
        const JobRecord* record = records[i].Get();
        if (record->CanEvict()) {
            ++finishedCount;
        }
    }
    while (finishedCount > finishedLimit) {
        const size_t recordCount = records.Count();
        size_t victimIndex = recordCount;
        for (size_t i = 0; i < recordCount; ++i) {
            const JobRecord* record = records[i].Get();
            if (record->CanEvict() && (victimIndex == recordCount || record->completionOrder < records[victimIndex]->completionOrder)) {
                victimIndex = i;
            }
        }
        if (victimIndex == recordCount) {
            break;
        }
        // Destroying a finished record joins its thread, which no longer needs the mutex.
        records.RemoveAt(victimIndex);
        --finishedCount;
    }
}

}  // namespace HarmonyMcp
