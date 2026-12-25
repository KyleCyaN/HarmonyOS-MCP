#include "Memory.h"

#include <stdio.h>
#include <stdlib.h>

namespace HarmonyMcp {

namespace {

void ReportOutOfMemory() {
    fputs("fatal: out of memory\n", stderr);
    abort();
}

}  // namespace

void* AllocateMemory(size_t byteCount) {
    // A zero byte request still yields a non-null block.
    size_t requestedBytes = byteCount == 0 ? 1 : byteCount;
    void* address = malloc(requestedBytes);
    if (address == nullptr) {
        ReportOutOfMemory();
    }
    return address;
}

void FreeMemory(void* address) noexcept {
    free(address);
}

}  // namespace HarmonyMcp
