#include "Core/Thread.h"

#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>

namespace HarmonyMcp {

static_assert(sizeof(void*) == sizeof(SRWLOCK), "Mutex storage must match SRWLOCK");
static_assert(sizeof(void*) == sizeof(HANDLE), "Handle storage must match HANDLE");
static_assert(sizeof(unsigned) == sizeof(DWORD), "Exit code width must match DWORD");

namespace {

void InitializeLockStorage(void* storage) noexcept {
    SRWLOCK* lock = reinterpret_cast<SRWLOCK*>(storage);
    InitializeSRWLock(lock);
}

struct ThreadStartRecord {
    ThreadFunction function;
    void* context;
};

unsigned __stdcall ThreadEntry(void* rawRecord) {
    ThreadStartRecord* record = static_cast<ThreadStartRecord*>(rawRecord);
    ThreadFunction function = record->function;
    void* context = record->context;
    delete record;
    if (function != nullptr) {
        function(context);
    }
    return 0;
}

}  // namespace

Mutex::Mutex() noexcept : lockStorage(nullptr) {
    // SRWLOCK is a single pointer; the storage lives in this object's member.
    InitializeLockStorage(&lockStorage);
}

void Mutex::Lock() noexcept {
    AcquireSRWLockExclusive(reinterpret_cast<SRWLOCK*>(&lockStorage));
}

void Mutex::Unlock() noexcept {
    ReleaseSRWLockExclusive(reinterpret_cast<SRWLOCK*>(&lockStorage));
}

MutexLock::MutexLock(Mutex& target) noexcept : mutex(target) {
    mutex.Lock();
}

MutexLock::~MutexLock() {
    mutex.Unlock();
}

Event::Event() : handle(nullptr) {
    handle = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (handle == nullptr) {
        fputs("fatal: cannot create event", stderr);
        abort();
    }
}

Event::~Event() {
    if (handle != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle));
    }
}

void Event::Signal() noexcept {
    if (handle != nullptr) {
        SetEvent(static_cast<HANDLE>(handle));
    }
}

bool Event::IsSignaled() const noexcept {
    if (handle == nullptr) {
        return false;
    }
    return WaitForSingleObject(static_cast<HANDLE>(handle), 0) == WAIT_OBJECT_0;
}

bool Event::Wait(uint32_t timeoutMilliseconds) const noexcept {
    if (handle == nullptr) {
        return false;
    }
    return WaitForSingleObject(static_cast<HANDLE>(handle), timeoutMilliseconds) == WAIT_OBJECT_0;
}

void* Event::Handle() const noexcept {
    return handle;
}

Thread::~Thread() {
    Join();
}

bool Thread::Start(ThreadFunction function, void* context) {
    if (handle != nullptr) {
        return false;
    }
    ThreadStartRecord* record = new ThreadStartRecord;
    record->function = function;
    record->context = context;
    unsigned threadId = 0;
    uintptr_t threadHandle = _beginthreadex(nullptr, 0, ThreadEntry, record, 0, &threadId);
    if (threadHandle == 0) {
        delete record;
        return false;
    }
    handle = reinterpret_cast<void*>(threadHandle);
    return true;
}

bool Thread::Wait(uint32_t timeoutMilliseconds) noexcept {
    if (handle == nullptr) {
        return true;
    }
    return WaitForSingleObject(static_cast<HANDLE>(handle), timeoutMilliseconds) == WAIT_OBJECT_0;
}

void Thread::Join() noexcept {
    if (handle == nullptr) {
        return;
    }
    WaitForSingleObject(static_cast<HANDLE>(handle), INFINITE);
    CloseHandle(static_cast<HANDLE>(handle));
    handle = nullptr;
}

void* Thread::Handle() const noexcept {
    return handle;
}

}  // namespace HarmonyMcp
