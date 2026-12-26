#pragma once

#include <stdint.h>

#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct PortOwner {
    bool found = false;                 // a process listens on the port
    int64_t processId = 0;
    String executable;                 // actual image path from the process handle
    Array<String> arguments;            // command line, first the program; empty when it cannot be read
    uint64_t created = 0;               // Windows process creation timestamp
};

// The unique process that owns a loopback TCP port of this computer (IPv4).
using PortOwnerFunction = PortOwner (*)(uint16_t port);
PortOwner FindPortOwner(uint16_t port);

// Pin local TCP targets across HDC operations. USB and remote targets have no local listener.
class LocalDeviceIdentity {
public:
    bool Capture(const String& serial, String& problem, PortOwnerFunction lookup = FindPortOwner);
    bool Verify(String& problem) const;
    bool SameOwner(const LocalDeviceIdentity& other) const noexcept {
        return captured && other.captured && port == other.port && pid == other.pid && created == other.created;
    }
    int64_t ProcessId() const noexcept { return pid; }
private:
    PortOwnerFunction findOwner = nullptr;
    uint16_t port = 0;
    int64_t pid = 0;
    uint64_t created = 0;
    bool captured = false;
};
// Unique owner of 127.0.0.1:port (including wildcard listeners), or 0 on ambiguity/failure.
uint32_t LoopbackListenerPid(uint16_t port);
bool IsDeviceOfEmulator(PortOwnerFunction findOwner, const String& serial, const String& emulatorName,
                        const String& executable = String(), const String& instanceRoot = String(), int64_t* observedPid = nullptr);

}  // namespace HarmonyMcp
