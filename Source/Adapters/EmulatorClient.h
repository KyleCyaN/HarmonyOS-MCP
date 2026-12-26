#pragma once

#include "App/Configuration.h"
#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/PortOwner.h"
#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

struct EmulatorOutcome {
    bool succeeded = false;
    bool completed = false;            // normal process completion with untruncated diagnostics
    bool started = false;              // the command could have affected the emulator, even on cancellation
    String output;
    String problem;                     // text for the user, empty on success
};

struct EmulatorInstance {
    String name;
    String deviceType;
    String deviceModel;
    String osVersion;
    String instancePath;
    int64_t hdcPort = 0;                // 0: unknown
    bool runningKnown = false;
    bool running = false;
};

struct EmulatorImage {
    String softwareVersion;
    String deviceType;
    String osVersion;
    String releaseType;
    bool downloaded = false;
    bool upgradable = false;
};

struct EmulatorCreateRequest {
    String name;
    String deviceType;
    String osVersion;
    String screenProfile;               // empty: default
    int64_t storageGigabytes = 0;       // 0: default
    int64_t memoryGigabytes = 0;        // 0: default
};

struct EmulatorStartRequest {
    String name;
    int64_t hdcPort = 0;                // 0: chosen by the emulator
    bool coldBoot = false;
    bool withoutWindow = false;
};

struct EmulatorControlTarget {
    String serial;
    int64_t pid = 0;
    PortOwnerFunction findOwner = nullptr;
    LocalDeviceIdentity identity;
};

bool IsValidEmulatorName(const String& name) noexcept;
bool ParseEmulatorInstances(const String& output, Array<EmulatorInstance>& instances);   // output of "-list -details"
bool ParseEmulatorImages(const String& output, Array<EmulatorImage>& images);            // output of "-imageList"

class EmulatorClient {
public:
    EmulatorClient(const Configuration& usedConfiguration, const Event* cancellationEvent) noexcept;   // both must outlive the client
    EmulatorOutcome Run(const Array<String>& arguments, uint32_t timeoutMilliseconds) const;
    bool ListInstances(Array<EmulatorInstance>& instances, String& problem, uint32_t timeoutMilliseconds = 30000) const;
    bool ListImages(const String& deviceType, Array<EmulatorImage>& images, String& problem) const;
    bool Create(const EmulatorCreateRequest& request, String& problem) const;
    bool Delete(const String& name, String& problem) const;
    bool Start(const EmulatorStartRequest& request, String& problem) const;        // returns before the system has booted
    bool Stop(const String& name, uint32_t timeoutMilliseconds, String& problem, const EmulatorControlTarget* target = nullptr) const;
    EmulatorOutcome Simulate(const String& name, const Array<String>& arguments, uint32_t timeoutMilliseconds = 60000) const;
private:
    bool FindInstance(const String& name, bool& found, EmulatorInstance& instance, String& problem, uint32_t timeoutMilliseconds = 30000) const;
    const Configuration& configuration;
    const Event* cancellation;
};

}  // namespace HarmonyMcp
