#include "App/JobManager.h"

#include <windows.h>

namespace HarmonyMcp {

struct JobManager::JobRecord {
    JobManager* manager = nullptr;
    String identifier;
    String title;
    OwnedPointer<JobTask> task;
    JobProgress progress;
    JsonValue result;                 // this and the following five members are guarded by JobManager::mutex
    JobState state = JobState::Running;
    uint64_t startTick = 0;
    uint64_t endTick = 0;
    size_t waiterCount = 0;
    bool cancelRequested = false;
    Event cancellation;
    Event finished;
    Thread thread;                    // last member: destroyed (joined) first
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

String JobProgress::Latest() const {
    MutexLock lock(mutex);
    return latest;
}

JobManager::JobManager(size_t finishedJobLimit)
    : finishedLimit(finishedJobLimit), nextNumber(1), shuttingDown(false) {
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

String JobManager::Start(const String& title, OwnedPointer<JobTask> task) {
    if (!task) {
        return String();
    }
    MutexLock lock(mutex);
    if (shuttingDown) {
        return String();
    }
    RemoveOldJobs();
    JobRecord* record = new JobRecord();
    record->manager = this;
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

void JobManager::RunJob(void* rawRecord) {
    JobRecord* record = static_cast<JobRecord*>(rawRecord);
    JsonValue result;
    const bool succeeded = record->task->Run(record->cancellation, record->progress, result);
    {
        MutexLock lock(record->manager->mutex);
        record->result = Move(result);
        record->endTick = GetTickCount64();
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

void JobManager::FillSnapshot(const JobRecord& record, JobSnapshot& snapshot) {
    snapshot.identifier = record.identifier;
    snapshot.title = record.title;
    snapshot.state = record.state;
    snapshot.progress = record.progress.Latest();
    snapshot.result = record.result;
    if (record.state == JobState::Running) {
        snapshot.elapsedMilliseconds = GetTickCount64() - record.startTick;
    } else {
        snapshot.elapsedMilliseconds = record.endTick - record.startTick;
    }
}

bool JobManager::Snapshot(const String& identifier, JobSnapshot& snapshot) const {
    MutexLock lock(mutex);
    const JobRecord* record = FindRecord(identifier);
    if (record == nullptr) {
        return false;
    }
    FillSnapshot(*record, snapshot);
    return true;
}

Array<JobSnapshot> JobManager::List() const {
    MutexLock lock(mutex);
    Array<JobSnapshot> snapshots;
    snapshots.Reserve(records.Count());
    for (size_t i = 0; i < records.Count(); ++i) {
        JobSnapshot snapshot;
        FillSnapshot(*records[i], snapshot);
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
    HANDLE finishedHandle = nullptr;
    HANDLE handles[2];
    DWORD handleCount = 0;
    {
        MutexLock lock(mutex);
        JobRecord* record = FindRecord(identifier);
        if (record == nullptr) {
            return false;
        }
        if (record->state != JobState::Running) {
            return true;
        }
        ++record->waiterCount;
        finishedHandle = static_cast<HANDLE>(record->finished.Handle());
    }
    handles[handleCount] = finishedHandle;
    ++handleCount;
    if (cancellation != nullptr) {
        handles[handleCount] = static_cast<HANDLE>(cancellation->Handle());
        ++handleCount;
    }
    const DWORD waitResult = WaitForMultipleObjects(handleCount, handles, FALSE, timeoutMilliseconds);
    const bool finished = waitResult == WAIT_OBJECT_0;
    {
        MutexLock lock(mutex);
        JobRecord* record = FindRecord(identifier);
        if (record != nullptr) {
            --record->waiterCount;
        }
    }
    return finished;
}

void JobManager::RemoveOldJobs() {
    size_t finishedCount = 0;
    for (size_t i = 0; i < records.Count(); ++i) {
        if (records[i]->state != JobState::Running) {
            ++finishedCount;
        }
    }
    while (finishedCount > finishedLimit) {
        const size_t recordCount = records.Count();
        size_t victimIndex = recordCount;
        for (size_t i = 0; i < recordCount; ++i) {
            const JobRecord* record = records[i].Get();
            if (record->state != JobState::Running && record->waiterCount == 0) {
                victimIndex = i;
                break;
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
