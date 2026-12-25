#pragma once

#include <stdint.h>

#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct PortOwner {
    bool found = false;                 // a process listens on the port
    int64_t processId = 0;
    Array<String> arguments;            // command line, first the program; empty when it cannot be read
};

// The process that listens on a TCP port of this computer (IPv4).
PortOwner FindPortOwner(uint16_t port);

}  // namespace HarmonyMcp
