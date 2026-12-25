#pragma once

#include <stddef.h>

#include "Memory.h"

namespace HarmonyMcp {

template <typename T>
class Array {
public:
    Array() noexcept = default;
    Array(const Array& other);
    Array(Array&& other) noexcept;
    Array& operator=(const Array& other);      // copy-and-swap
    Array& operator=(Array&& other) noexcept;  // self-move safe
    ~Array();
    size_t Count() const noexcept;
    bool IsEmpty() const noexcept;
    T& operator[](size_t index) noexcept;
    const T& operator[](size_t index) const noexcept;
    T& Last() noexcept;
    const T& Last() const noexcept;
    T* Data() noexcept;
    const T* Data() const noexcept;
    void Reserve(size_t minimumCapacity);
    void Push(const T& value);
    void Push(T&& value);
    void RemoveAt(size_t index);               // keeps order
    void Clear() noexcept;                     // destroys items, keeps capacity
    T* begin() noexcept;
    T* end() noexcept;
    const T* begin() const noexcept;
    const T* end() const noexcept;
private:
    T* items = nullptr;
    size_t itemCount = 0;
    size_t itemCapacity = 0;

    void Grow(size_t newCapacity);
};

template <typename T>
Array<T>::Array(const Array& other) {
    Reserve(other.itemCount);
    for (size_t i = 0; i < other.itemCount; ++i) {
        new (PlacementTag{}, items + i) T(other.items[i]);
    }
    itemCount = other.itemCount;
}

template <typename T>
Array<T>::Array(Array&& other) noexcept
    : items(other.items), itemCount(other.itemCount), itemCapacity(other.itemCapacity) {
    other.items = nullptr;
    other.itemCount = 0;
    other.itemCapacity = 0;
}

template <typename T>
Array<T>& Array<T>::operator=(const Array& other) {
    if (this != &other) {
        Array<T> copy(other);
        Swap(*this, copy);
    }
    return *this;
}

template <typename T>
Array<T>& Array<T>::operator=(Array<T>&& other) noexcept {
    if (this != &other) {
        Clear();
        FreeMemory(items);
        items = other.items;
        itemCount = other.itemCount;
        itemCapacity = other.itemCapacity;
        other.items = nullptr;
        other.itemCount = 0;
        other.itemCapacity = 0;
    }
    return *this;
}

template <typename T>
Array<T>::~Array() {
    Clear();
    FreeMemory(items);
}

template <typename T>
size_t Array<T>::Count() const noexcept {
    return itemCount;
}

template <typename T>
bool Array<T>::IsEmpty() const noexcept {
    return itemCount == 0;
}

template <typename T>
T& Array<T>::operator[](size_t index) noexcept {
    return items[index];
}

template <typename T>
const T& Array<T>::operator[](size_t index) const noexcept {
    return items[index];
}

template <typename T>
T& Array<T>::Last() noexcept {
    return items[itemCount - 1];
}

template <typename T>
const T& Array<T>::Last() const noexcept {
    return items[itemCount - 1];
}

template <typename T>
T* Array<T>::Data() noexcept {
    return items;
}

template <typename T>
const T* Array<T>::Data() const noexcept {
    return items;
}

template <typename T>
void Array<T>::Reserve(size_t minimumCapacity) {
    if (minimumCapacity > itemCapacity) {
        Grow(minimumCapacity);
    }
}

template <typename T>
void Array<T>::Push(const T& value) {
    // The value may alias an element that a growth would relocate.
    if (itemCount == itemCapacity) {
        T temporary(value);
        size_t newCapacity = itemCapacity == 0 ? 8 : itemCapacity * 2;
        Grow(newCapacity);
        new (PlacementTag{}, items + itemCount) T(Move(temporary));
        ++itemCount;
        return;
    }
    new (PlacementTag{}, items + itemCount) T(value);
    ++itemCount;
}

template <typename T>
void Array<T>::Push(T&& value) {
    if (itemCount == itemCapacity) {
        T temporary(Move(value));
        size_t newCapacity = itemCapacity == 0 ? 8 : itemCapacity * 2;
        Grow(newCapacity);
        new (PlacementTag{}, items + itemCount) T(Move(temporary));
        ++itemCount;
        return;
    }
    new (PlacementTag{}, items + itemCount) T(Move(value));
    ++itemCount;
}

template <typename T>
void Array<T>::RemoveAt(size_t index) {
    if (index >= itemCount) {
        return;
    }
    for (size_t i = index; i + 1 < itemCount; ++i) {
        items[i] = Move(items[i + 1]);
    }
    --itemCount;
    items[itemCount].~T();
}

template <typename T>
void Array<T>::Clear() noexcept {
    for (size_t i = 0; i < itemCount; ++i) {
        items[i].~T();
    }
    itemCount = 0;
}

template <typename T>
T* Array<T>::begin() noexcept {
    return items;
}

template <typename T>
T* Array<T>::end() noexcept {
    return items + itemCount;
}

template <typename T>
const T* Array<T>::begin() const noexcept {
    return items;
}

template <typename T>
const T* Array<T>::end() const noexcept {
    return items + itemCount;
}

template <typename T>
void Array<T>::Grow(size_t newCapacity) {
    const size_t maximumItemCount = static_cast<size_t>(-1) / sizeof(T);
    if (newCapacity > maximumItemCount) {
        // Out of addressable range: report through the allocator.
        AllocateMemory(static_cast<size_t>(-1));
        return;
    }
    if (newCapacity <= itemCapacity) {
        return;
    }
    T* newItems = static_cast<T*>(AllocateMemory(newCapacity * sizeof(T)));
    for (size_t i = 0; i < itemCount; ++i) {
        new (PlacementTag{}, newItems + i) T(Move(items[i]));
        items[i].~T();
    }
    FreeMemory(items);
    items = newItems;
    itemCapacity = newCapacity;
}

}  // namespace HarmonyMcp
