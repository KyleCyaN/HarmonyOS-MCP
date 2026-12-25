#pragma once

#include "Core/Memory.h"

namespace HarmonyMcp {

class Mutex {                       // wraps an SRWLOCK stored in lockStorage; not recursive
public:
    Mutex() noexcept;
    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;
    void Lock() noexcept;
    void Unlock() noexcept;
private:
    void* lockStorage;              // same layout as SRWLOCK; checked with static_assert in Thread.cpp
};

class MutexLock {                   // locks in the constructor, unlocks in the destructor
public:
    explicit MutexLock(Mutex& target) noexcept;
    MutexLock(const MutexLock&) = delete;
    MutexLock& operator=(const MutexLock&) = delete;
    ~MutexLock();
private:
    Mutex& mutex;
};

class Event {                       // manual-reset event
public:
    Event();
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
    ~Event();
    void Signal() noexcept;
    bool IsSignaled() const noexcept;
    bool Wait(uint32_t timeoutMilliseconds) const noexcept;   // true when signaled in time
    void* Handle() const noexcept;
private:
    void* handle;
};

using ThreadFunction = void (*)(void* context);

class Thread {
public:
    Thread() noexcept = default;
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;
    ~Thread();                                          // joins when still running
    bool Start(ThreadFunction function, void* context); // false when already started or creation fails
    bool Wait(uint32_t timeoutMilliseconds) noexcept;   // true when finished or never started
    void Join() noexcept;
    void* Handle() const noexcept;
private:
    void* handle = nullptr;
};

}  // namespace HarmonyMcp
