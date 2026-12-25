#include "TestFramework.h"

#include "Core/Thread.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

struct ThreadContext {
    volatile long counter = 0;
};

void IncrementOnce(void* rawContext) {
    ThreadContext* context = static_cast<ThreadContext*>(rawContext);
    InterlockedIncrement(&context->counter);
}

void DelayThenSignal(void* rawContext) {
    Event* event = static_cast<Event*>(rawContext);
    Sleep(200);
    event->Signal();
}

struct CounterContext {
    Mutex* mutex = nullptr;
    int* counter = nullptr;
    int incrementCount = 0;
};

void IncrementCounter(void* rawContext) {
    CounterContext* context = static_cast<CounterContext*>(rawContext);
    for (int i = 0; i < context->incrementCount; ++i) {
        MutexLock lock(*context->mutex);
        *context->counter = *context->counter + 1;
    }
}

}  // namespace

TEST_CASE(ThreadRunsAndJoins) {
    ThreadContext context;
    Thread thread;
    REQUIRE(thread.Start(IncrementOnce, &context));
    thread.Join();
    CHECK_INTEGER(context.counter, 1);
    CHECK(thread.Handle() == nullptr);
}

TEST_CASE(EventSignalAndWait) {
    Event event;
    CHECK(!event.Wait(50));
    event.Signal();
    CHECK(event.IsSignaled());
    CHECK(event.Wait(50));

    Event delayed;
    Thread thread;
    REQUIRE(thread.Start(DelayThenSignal, &delayed));
    CHECK(delayed.Wait(5000));
    thread.Join();
}

TEST_CASE(MutexProtectsCounter) {
    Mutex mutex;
    int counter = 0;
    CounterContext contexts[4];
    Thread threads[4];
    for (int i = 0; i < 4; ++i) {
        contexts[i].mutex = &mutex;
        contexts[i].counter = &counter;
        contexts[i].incrementCount = 10000;
        REQUIRE(threads[i].Start(IncrementCounter, &contexts[i]));
    }
    for (int i = 0; i < 4; ++i) {
        threads[i].Join();
    }
    CHECK_INTEGER(counter, 40000);
}

}  // namespace HarmonyMcp
