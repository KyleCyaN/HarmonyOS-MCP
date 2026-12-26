#pragma once

#include "Core/PortOwner.h"

namespace HarmonyMcp {

inline PortOwner FakeLocalPortOwner(uint16_t port) {
    PortOwner owner;
    owner.found = true;
    owner.processId = 42;
    owner.created = port;
    return owner;
}

}  // namespace HarmonyMcp
