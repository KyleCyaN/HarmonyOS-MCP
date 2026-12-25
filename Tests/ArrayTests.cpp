#include "TestFramework.h"

#include "../Source/Core/Array.h"
#include "../Source/Core/Memory.h"
#include "../Source/Core/String.h"

namespace HarmonyMcp {

namespace {

struct LiveCounter {
    int value;
    static int liveCount;

    explicit LiveCounter(int initialValue = 0) : value(initialValue) {
        ++liveCount;
    }

    LiveCounter(const LiveCounter& other) : value(other.value) {
        ++liveCount;
    }

    LiveCounter(LiveCounter&& other) noexcept : value(other.value) {
        ++liveCount;
    }

    LiveCounter& operator=(const LiveCounter& other) {
        value = other.value;
        return *this;
    }

    LiveCounter& operator=(LiveCounter&& other) noexcept {
        value = other.value;
        return *this;
    }

    ~LiveCounter() {
        --liveCount;
    }
};

int LiveCounter::liveCount = 0;

}  // namespace

TEST_CASE(ArrayStartsEmpty) {
    Array<int> values;
    CHECK_INTEGER(values.Count(), 0);
    CHECK(values.IsEmpty());
    CHECK(values.begin() == values.end());
}

TEST_CASE(ArrayPushKeepsOrderAcrossGrowth) {
    Array<int> values;
    for (int i = 0; i < 100; ++i) {
        values.Push(i);
    }
    CHECK_INTEGER(values.Count(), 100);
    for (size_t i = 0; i < values.Count(); ++i) {
        CHECK_INTEGER(values[i], static_cast<int>(i));
    }
    CHECK_INTEGER(values.Last(), 99);
}

TEST_CASE(ArrayPushOwnElementDuringGrowth) {
    Array<String> values;
    for (int i = 0; i < 8; ++i) {
        values.Push("item" + String::FromInteger(i));
    }
    CHECK_INTEGER(values.Count(), 8);
    values.Push(values[0]);
    CHECK_INTEGER(values.Count(), 9);
    CHECK_TEXT(values.Last().Data(), "item0");
    CHECK_TEXT(values[0].Data(), "item0");
    for (int i = 0; i < 8; ++i) {
        CHECK_TEXT(values[static_cast<size_t>(i)].Data(),
            ("item" + String::FromInteger(i)).Data());
    }
}

TEST_CASE(ArrayCopyIsIndependent) {
    Array<int> values;
    values.Push(1);
    values.Push(2);

    Array<int> copy(values);
    copy.Push(3);
    CHECK_INTEGER(values.Count(), 2);
    CHECK_INTEGER(copy.Count(), 3);
    CHECK_INTEGER(values[1], 2);
    CHECK_INTEGER(copy[2], 3);

    Array<int> assigned;
    assigned = values;
    values.Clear();
    CHECK_INTEGER(assigned.Count(), 2);
    CHECK_INTEGER(assigned[0], 1);
}

TEST_CASE(ArrayMoveEmptiesSource) {
    Array<int> values;
    values.Push(10);
    values.Push(20);

    Array<int> moved(Move(values));
    CHECK(values.IsEmpty());
    CHECK_INTEGER(moved.Count(), 2);
    CHECK_INTEGER(moved[0], 10);
    CHECK_INTEGER(moved[1], 20);

    Array<int> assigned;
    assigned = Move(moved);
    CHECK(moved.IsEmpty());
    CHECK_INTEGER(assigned.Count(), 2);
    CHECK_INTEGER(assigned.Last(), 20);
}

TEST_CASE(ArrayRemoveAtKeepsOrder) {
    Array<int> values;
    values.Push(1);
    values.Push(2);
    values.Push(3);
    values.Push(4);

    values.RemoveAt(1);
    CHECK_INTEGER(values.Count(), 3);
    CHECK_INTEGER(values[0], 1);
    CHECK_INTEGER(values[1], 3);
    CHECK_INTEGER(values[2], 4);

    values.RemoveAt(10);
    CHECK_INTEGER(values.Count(), 3);
    CHECK_INTEGER(values.Last(), 4);
}

TEST_CASE(ArrayDestroysEveryItem) {
    {
        Array<LiveCounter> values;
        for (int i = 0; i < 20; ++i) {
            values.Push(LiveCounter(i));
        }
        CHECK_INTEGER(LiveCounter::liveCount, 20);

        values.RemoveAt(0);
        CHECK_INTEGER(LiveCounter::liveCount, 19);

        values.Clear();
        CHECK_INTEGER(LiveCounter::liveCount, 0);
    }
    CHECK_INTEGER(LiveCounter::liveCount, 0);

    {
        Array<LiveCounter> values;
        values.Push(LiveCounter(1));
        values.Push(LiveCounter(2));
        CHECK_INTEGER(LiveCounter::liveCount, 2);
    }
    CHECK_INTEGER(LiveCounter::liveCount, 0);
}

TEST_CASE(ArrayRangeFor) {
    Array<int> values;
    for (int i = 1; i <= 10; ++i) {
        values.Push(i);
    }
    int sum = 0;
    for (const int& value : values) {
        sum += value;
    }
    CHECK_INTEGER(sum, 55);
}

TEST_CASE(OwnedPointerDeletesOnce) {
    {
        OwnedPointer<LiveCounter> pointer(new LiveCounter(5));
        REQUIRE(pointer.Get() != nullptr);
        CHECK_INTEGER(LiveCounter::liveCount, 1);
        CHECK_INTEGER(pointer->value, 5);
        CHECK_INTEGER((*pointer).value, 5);
        CHECK(pointer.Get() != nullptr);
    }
    CHECK_INTEGER(LiveCounter::liveCount, 0);

    {
        OwnedPointer<LiveCounter> pointer(new LiveCounter(6));
        LiveCounter* raw = pointer.Release();
        CHECK(pointer.Get() == nullptr);
        CHECK(!pointer);
        delete raw;
        CHECK_INTEGER(LiveCounter::liveCount, 0);
    }
    CHECK_INTEGER(LiveCounter::liveCount, 0);
}

TEST_CASE(OwnedPointerMoveTransfers) {
    {
        OwnedPointer<LiveCounter> source(new LiveCounter(7));
        OwnedPointer<LiveCounter> target(Move(source));
        CHECK(source.Get() == nullptr);
        CHECK(target.Get() != nullptr);
        CHECK_INTEGER(LiveCounter::liveCount, 1);

        OwnedPointer<LiveCounter> assigned;
        assigned = Move(target);
        CHECK(target.Get() == nullptr);
        CHECK_INTEGER(assigned->value, 7);
        CHECK_INTEGER(LiveCounter::liveCount, 1);
    }
    CHECK_INTEGER(LiveCounter::liveCount, 0);

    {
        OwnedPointer<LiveCounter> pointer(new LiveCounter(8));
        OwnedPointer<LiveCounter>& self = pointer;
        pointer = Move(self);
        CHECK(pointer.Get() != nullptr);
        CHECK_INTEGER(LiveCounter::liveCount, 1);
    }
    CHECK_INTEGER(LiveCounter::liveCount, 0);
}

}  // namespace HarmonyMcp
