#include "TestFramework.h"

#include "Adapters/HdcClient.h"
#include "Core/SystemLock.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

struct LockAttempt {
    String name;
    uint32_t timeoutMilliseconds = 0;
    const Event* cancellation = nullptr;
    LockOutcome outcome = LockOutcome::Failed;
};

void TryLock(void* rawAttempt) {
    LockAttempt* attempt = static_cast<LockAttempt*>(rawAttempt);
    SystemLock lock(attempt->name);
    attempt->outcome = lock.Lock(attempt->timeoutMilliseconds, attempt->cancellation);
}

LockOutcome LockOnOtherThread(const String& name, uint32_t timeoutMilliseconds, const Event* cancellation) {
    LockAttempt attempt;
    attempt.name = name;
    attempt.timeoutMilliseconds = timeoutMilliseconds;
    attempt.cancellation = cancellation;
    Thread thread;
    if (!thread.Start(TryLock, &attempt)) {
        return LockOutcome::Failed;
    }
    thread.Join();
    return attempt.outcome;
}

}  // namespace

TEST_CASE(SystemLockExcludes) {
    // A backslash in the name must not matter.
    const String name = String("Test\\") + MakeUniqueName();
    SystemLock lock(name);
    CHECK(lock.Lock(0, nullptr) == LockOutcome::Locked);
    CHECK(lock.Lock(0, nullptr) == LockOutcome::Locked);
    CHECK(LockOnOtherThread(name, 50, nullptr) == LockOutcome::TimedOut);
    CHECK(LockOnOtherThread(name + String("-other"), 0, nullptr) == LockOutcome::Locked);
    lock.Unlock();
    lock.Unlock();
    CHECK(LockOnOtherThread(name, 0, nullptr) == LockOutcome::Locked);
    // The other thread unlocked in the destructor.
    CHECK(lock.Lock(0, nullptr) == LockOutcome::Locked);
}

TEST_CASE(SystemLockCancelled) {
    const String name = MakeUniqueName();
    Event cancellation;
    CHECK(LockOnOtherThread(name, 0, &cancellation) == LockOutcome::Locked);
    SystemLock lock(name);
    REQUIRE(lock.Lock(0, nullptr) == LockOutcome::Locked);
    CHECK(LockOnOtherThread(name, 50, &cancellation) == LockOutcome::TimedOut);

    LockAttempt attempt;
    attempt.name = name;
    attempt.timeoutMilliseconds = 60000;
    attempt.cancellation = &cancellation;
    const uint64_t start = GetTickCount64();
    Thread thread;
    REQUIRE(thread.Start(TryLock, &attempt));
    Sleep(100);
    cancellation.Signal();
    thread.Join();
    CHECK(attempt.outcome == LockOutcome::Cancelled);
    CHECK(GetTickCount64() - start < 30000);

    // A cancelled call does not take a free lock.
    lock.Unlock();
    CHECK(LockOnOtherThread(name, 0, &cancellation) == LockOutcome::Cancelled);
}

}  // namespace HarmonyMcp
