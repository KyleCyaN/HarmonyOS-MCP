#include "Core/SystemLock.h"

#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

SystemLock::SystemLock(const String& name) : handle(nullptr), locked(false), systemError(0) {
    // Windows allows a backslash only after the prefix.
    const WideString wideName(String("Local\\") + name.Replace(String("\\"), String("/")));
    // SYNCHRONIZE is all the lock needs. More would fail for a lock that a process with higher rights created.
    handle = CreateMutexExW(nullptr, wideName.Data(), 0, SYNCHRONIZE);
    if (handle == nullptr) {
        systemError = static_cast<uint32_t>(GetLastError());
    }
}

SystemLock::~SystemLock() {
    Unlock();
    if (handle != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle));
    }
}

LockOutcome SystemLock::Lock(uint32_t timeoutMilliseconds, const Event* cancellation) noexcept {
    if (locked) {
        return LockOutcome::Locked;
    }
    if (handle == nullptr) {
        return LockOutcome::Failed;
    }
    HANDLE handles[2] = {nullptr, nullptr};
    DWORD handleCount = 0;
    if (cancellation != nullptr) {
        // The first signaled handle wins, so a cancelled call never takes the lock.
        handles[handleCount] = static_cast<HANDLE>(cancellation->Handle());
        ++handleCount;
    }
    const DWORD lockIndex = handleCount;
    handles[handleCount] = static_cast<HANDLE>(handle);
    ++handleCount;
    const DWORD waited = WaitForMultipleObjects(handleCount, handles, FALSE, timeoutMilliseconds);
    if (waited == WAIT_TIMEOUT) {
        return LockOutcome::TimedOut;
    }
    // Abandoned: the owner ended without unlocking. The lock is ours then.
    if (waited == WAIT_OBJECT_0 + lockIndex || waited == WAIT_ABANDONED_0 + lockIndex) {
        locked = true;
        return LockOutcome::Locked;
    }
    if (cancellation != nullptr && waited == WAIT_OBJECT_0) {
        return LockOutcome::Cancelled;
    }
    systemError = static_cast<uint32_t>(GetLastError());
    return LockOutcome::Failed;
}

void SystemLock::Unlock() noexcept {
    if (!locked) {
        return;
    }
    ReleaseMutex(static_cast<HANDLE>(handle));
    locked = false;
}

uint32_t SystemLock::SystemError() const noexcept {
    return systemError;
}

}  // namespace HarmonyMcp
