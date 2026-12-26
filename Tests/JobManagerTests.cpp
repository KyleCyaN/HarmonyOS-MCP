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

class GatedImageTask : public JobTask {
public:
    explicit GatedImageTask(const Event& gate) : ready(gate) {}

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        while (!ready.Wait(10)) {
            if (cancellation.IsSignaled()) {
                return false;
            }
        }
        progress.SetJpeg("YWJj");
        result = JsonValue::NewObject();
        result.SetInteger("frames", 1);
        return true;
    }
private:
    const Event& ready;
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
    REQUIRE(manager.List().Count() == 1);
    CHECK(manager.List()[0].result.IsNull());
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

TEST_CASE(WithdrawnCancelLeavesJobRunning) {
    JobManager jobs;
    const String id = jobs.Start("pending", MakeBlockingTask());
    REQUIRE(!id.IsEmpty());
    Event withdrawn;
    withdrawn.Signal();
    JobSnapshot snapshot;
    bool running = true;
    CHECK(!jobs.CancelAndSnapshot(id, snapshot, running, 1000, &withdrawn));
    CHECK(!running);
    CHECK(!jobs.WaitForFinish(id, 100, nullptr));
    REQUIRE(jobs.Snapshot(id, snapshot));
    CHECK(snapshot.state == JobState::Running);
    CHECK(jobs.Cancel(id));
    CHECK(jobs.WaitForFinish(id, 2000, nullptr));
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

TEST_CASE(JobLimitUsesCompletionOrder) {
    Event gate;
    JobManager jobs(2);
    const String image = jobs.Start("capture", OwnedPointer<JobTask>(new GatedImageTask(gate)));
    REQUIRE(!image.IsEmpty());
    const String first = jobs.Start("first", MakeQuickTask(true));
    REQUIRE(jobs.WaitForFinish(first, 2000, nullptr));
    const String second = jobs.Start("second", MakeQuickTask(false));
    REQUIRE(jobs.WaitForFinish(second, 2000, nullptr));
    gate.Signal();
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(image, snapshot, 2000));
    REQUIRE(snapshot.state == JobState::Succeeded);
    REQUIRE(!jobs.Start("next", MakeBlockingTask()).IsEmpty());
    CHECK(!jobs.Snapshot(first, snapshot));
    CHECK(jobs.Snapshot(second, snapshot));
    REQUIRE(jobs.Snapshot(image, snapshot));
    CHECK_INTEGER(snapshot.result.GetInteger("frames"), 1);
    CHECK_TEXT(snapshot.jpeg.Data(), "YWJj");
}

TEST_CASE(JobLimitProtectsPendingRequest) {
    Event request;
    JobManager jobs(1);
    const String pending = jobs.Start("pending", MakeQuickTask(true), &request);
    REQUIRE(jobs.WaitForFinish(pending, 2000, nullptr));
    const String first = jobs.Start("first", MakeQuickTask(true));
    REQUIRE(jobs.WaitForFinish(first, 2000, nullptr));
    const String second = jobs.Start("second", MakeQuickTask(true));
    REQUIRE(jobs.WaitForFinish(second, 2000, nullptr));
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(pending, snapshot));
    CHECK_INTEGER(snapshot.result.GetInteger("value"), 7);
    CHECK(jobs.Snapshot(first, snapshot));
    jobs.ReleaseRequest(request, false);
    REQUIRE(!jobs.Start("next", MakeBlockingTask()).IsEmpty());
    CHECK(!jobs.Snapshot(pending, snapshot));
    CHECK(!jobs.Snapshot(first, snapshot));
    CHECK(jobs.Snapshot(second, snapshot));
}

TEST_CASE(JobSnapshotWaitAndCancel) {
    JobManager jobs;
    const String id = jobs.Start("download", MakeBlockingTask());
    Event stopWaiting;
    stopWaiting.Signal();
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(id, snapshot, 2000, &stopWaiting));
    CHECK(snapshot.state == JobState::Running);
    bool wasRunning = false;
    REQUIRE(jobs.CancelAndSnapshot(id, snapshot, wasRunning, 2000, nullptr));
    CHECK(wasRunning);
    CHECK(snapshot.state == JobState::Cancelled);
    REQUIRE(jobs.CancelAndSnapshot(id, snapshot, wasRunning, 2000, nullptr));
    CHECK(!wasRunning);
    CHECK(!jobs.CancelAndSnapshot("missing", snapshot, wasRunning, 2000, nullptr));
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

TEST_CASE(JobCapacityAndRequestHandoff) {
    JobManager jobs(50, 1);
    Event pending;
    const String id = jobs.Start("pending", MakeBlockingTask(), &pending);
    REQUIRE(!id.IsEmpty());
    CHECK(jobs.Start("excess", MakeQuickTask(true)).IsEmpty());
    jobs.ReleaseRequest(pending, true);
    REQUIRE(jobs.WaitForFinish(id, 2000, nullptr));
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(id, snapshot));
    CHECK(snapshot.state == JobState::Cancelled);

    const String detached = jobs.Start("detached", MakeBlockingTask(), &pending);
    REQUIRE(!detached.IsEmpty());
    jobs.ReleaseRequest(pending, false);
    jobs.ReleaseRequest(pending, true);
    CHECK(!jobs.WaitForFinish(detached, 20, nullptr));
    CHECK(jobs.Cancel(detached));
    pending.Signal();
    CHECK(jobs.Start("cancelled", MakeQuickTask(true), &pending).IsEmpty());
}

TEST_CASE(JobStateNames) {
    CHECK_TEXT(JobStateName(JobState::Running), "running");
    CHECK_TEXT(JobStateName(JobState::Succeeded), "succeeded");
    CHECK_TEXT(JobStateName(JobState::Failed), "failed");
    CHECK_TEXT(JobStateName(JobState::Cancelled), "cancelled");
}

}  // namespace HarmonyMcp
