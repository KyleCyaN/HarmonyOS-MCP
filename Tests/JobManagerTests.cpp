#include "TestFramework.h"

#include "App/JobManager.h"
#include "Core/Thread.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

class QuickTask : public JobTask {
public:
    explicit QuickTask(bool initialOutcome) : outcome(initialOutcome) {
    }
    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)cancellation;
        const String halfText("half");
        progress.Report(halfText);
        result = JsonValue::NewObject();
        result.SetInteger(String("value"), 7);
        return outcome;
    }
private:
    bool outcome;
};

class BlockingTask : public JobTask {
public:
    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        (void)progress;
        (void)result;
        cancellation.Wait(10000);
        return false;
    }
};

OwnedPointer<JobTask> MakeQuickTask(bool outcome) {
    return OwnedPointer<JobTask>(new QuickTask(outcome));
}

OwnedPointer<JobTask> MakeBlockingTask() {
    return OwnedPointer<JobTask>(new BlockingTask());
}

}  // namespace

TEST_CASE(JobSucceeds) {
    JobManager manager;
    const String identifier = manager.Start(String("build"), MakeQuickTask(true));
    CHECK_TEXT(identifier.Data(), "job-1");
    CHECK(manager.WaitForFinish(identifier, 5000, nullptr));
    JobSnapshot snapshot;
    REQUIRE(manager.Snapshot(identifier, snapshot));
    CHECK(snapshot.state == JobState::Succeeded);
    CHECK_TEXT(snapshot.title.Data(), "build");
    CHECK_TEXT(snapshot.progress.Data(), "half");
    const String serialized = snapshot.result.Serialize();
    CHECK_TEXT(serialized.Data(), "{\"value\":7}");
}

TEST_CASE(JobFails) {
    JobManager manager;
    const String identifier = manager.Start(String("build"), MakeQuickTask(false));
    REQUIRE(manager.WaitForFinish(identifier, 5000, nullptr));
    JobSnapshot snapshot;
    REQUIRE(manager.Snapshot(identifier, snapshot));
    CHECK(snapshot.state == JobState::Failed);
}

TEST_CASE(JobCancel) {
    JobManager manager;
    const String identifier = manager.Start(String("download"), MakeBlockingTask());
    JobSnapshot snapshot;
    REQUIRE(manager.Snapshot(identifier, snapshot));
    CHECK(snapshot.state == JobState::Running);
    CHECK(snapshot.result.IsNull());
    CHECK(manager.Cancel(identifier));
    REQUIRE(manager.WaitForFinish(identifier, 5000, nullptr));
    REQUIRE(manager.Snapshot(identifier, snapshot));
    CHECK(snapshot.state == JobState::Cancelled);
    CHECK(!manager.Cancel(identifier));
}

TEST_CASE(JobUnknown) {
    JobManager manager;
    const String unknown("job-99");
    JobSnapshot snapshot;
    CHECK(!manager.Snapshot(unknown, snapshot));
    CHECK(!manager.Cancel(unknown));
    CHECK(!manager.WaitForFinish(unknown, 50, nullptr));
    const String identifier = manager.Start(String("nothing"), OwnedPointer<JobTask>());
    CHECK(identifier.IsEmpty());
}

TEST_CASE(JobWaitTimeout) {
    JobManager manager;
    const String identifier = manager.Start(String("download"), MakeBlockingTask());
    const uint64_t startTick = GetTickCount64();
    CHECK(!manager.WaitForFinish(identifier, 50, nullptr));

    Event cancellation;
    cancellation.Signal();
    CHECK(!manager.WaitForFinish(identifier, 5000, &cancellation));

    const uint64_t elapsed = GetTickCount64() - startTick;
    CHECK(elapsed < 3000);
}

TEST_CASE(JobLimit) {
    JobManager manager(2);
    String lastIdentifier;
    for (int i = 0; i < 5; ++i) {
        const String identifier = manager.Start(String("quick"), MakeQuickTask(true));
        REQUIRE(manager.WaitForFinish(identifier, 5000, nullptr));
        lastIdentifier = identifier;
    }
    const Array<JobSnapshot> snapshots = manager.List();
    CHECK_INTEGER(snapshots.Count(), 3u);
    CHECK_TEXT(lastIdentifier.Data(), "job-5");
}

TEST_CASE(JobDestructorCancels) {
    const uint64_t startTick = GetTickCount64();
    {
        JobManager manager;
        const String identifier = manager.Start(String("download"), MakeBlockingTask());
        CHECK(!identifier.IsEmpty());
    }
    const uint64_t elapsed = GetTickCount64() - startTick;
    CHECK(elapsed < 5000);
}

TEST_CASE(JobStateNames) {
    CHECK_TEXT(JobStateName(JobState::Running), "running");
    CHECK_TEXT(JobStateName(JobState::Succeeded), "succeeded");
    CHECK_TEXT(JobStateName(JobState::Failed), "failed");
    CHECK_TEXT(JobStateName(JobState::Cancelled), "cancelled");
}

}  // namespace HarmonyMcp
