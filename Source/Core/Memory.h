#pragma once

#include <stddef.h>
#include <stdint.h>

namespace HarmonyMcp {

template <typename T> struct RemoveReference { using Type = T; };
template <typename T> struct RemoveReference<T&> { using Type = T; };
template <typename T> struct RemoveReference<T&&> { using Type = T; };

template <typename T>
constexpr typename RemoveReference<T>::Type&& Move(T&& value) noexcept {
    return static_cast<typename RemoveReference<T>::Type&&>(value);
}

template <typename T>
constexpr T&& Forward(typename RemoveReference<T>::Type& value) noexcept {
    return static_cast<T&&>(value);
}

template <typename T>
void Swap(T& left, T& right) noexcept {
    T temporary = Move(left);
    left = Move(right);
    right = Move(temporary);
}

// Both terminate the process when memory is exhausted; they never return nullptr for byteCount > 0.
void* AllocateMemory(size_t byteCount);
void FreeMemory(void* address) noexcept;

struct PlacementTag {};

}  // namespace HarmonyMcp

inline void* operator new(size_t, HarmonyMcp::PlacementTag, void* address) noexcept { return address; }
inline void operator delete(void*, HarmonyMcp::PlacementTag, void*) noexcept {}

namespace HarmonyMcp {

// Single owner of a heap object created with new.
template <typename T>
class OwnedPointer {
public:
    OwnedPointer() noexcept = default;
    explicit OwnedPointer(T* object) noexcept : pointer(object) {}
    OwnedPointer(OwnedPointer&& other) noexcept : pointer(other.Release()) {}
    OwnedPointer(const OwnedPointer&) = delete;
    OwnedPointer& operator=(const OwnedPointer&) = delete;
    OwnedPointer& operator=(OwnedPointer&& other) noexcept;   // resets, self-move safe
    ~OwnedPointer();
    T* Get() const noexcept;
    T* operator->() const noexcept;
    T& operator*() const noexcept;
    explicit operator bool() const noexcept;
    T* Release() noexcept;                 // gives up ownership
    void Reset(T* object = nullptr) noexcept;  // deletes the old object unless it is the same pointer
private:
    T* pointer = nullptr;
};

template <typename T>
OwnedPointer<T>& OwnedPointer<T>::operator=(OwnedPointer<T>&& other) noexcept {
    if (this != &other) {
        Reset(other.Release());
    }
    return *this;
}

template <typename T>
OwnedPointer<T>::~OwnedPointer() {
    Reset();
}

template <typename T>
T* OwnedPointer<T>::Get() const noexcept {
    return pointer;
}

template <typename T>
T* OwnedPointer<T>::operator->() const noexcept {
    return pointer;
}

template <typename T>
T& OwnedPointer<T>::operator*() const noexcept {
    return *pointer;
}

template <typename T>
OwnedPointer<T>::operator bool() const noexcept {
    return pointer != nullptr;
}

template <typename T>
T* OwnedPointer<T>::Release() noexcept {
    T* releasedPointer = pointer;
    pointer = nullptr;
    return releasedPointer;
}

template <typename T>
void OwnedPointer<T>::Reset(T* object) noexcept {
    if (pointer != object) {
        delete pointer;
        pointer = object;
    }
}

}  // namespace HarmonyMcp
