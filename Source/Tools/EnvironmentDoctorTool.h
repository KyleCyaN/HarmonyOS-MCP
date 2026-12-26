#pragma once

#include "App/Configuration.h"
#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/Memory.h"
#include "Core/String.h"
#include "Mcp/Tool.h"

namespace HarmonyMcp {

struct DoctorFacts {
    Array<String> missingComponents;      // "hdc: F:\...\hdc.exe" for every missing component
    String sdkVersion;                    // empty when unknown
    String sdkApiVersion;
    String hdcVersion;                    // first output line of "hdc -v", empty when it does not run
    bool hypervisorPresent = false;
    String imageRoot;                     // the configured directory or the default one, empty when unknown
    Array<String> installedImages;        // "HarmonyOS-7.0.0\phone_all_x86"
    Array<String> incompleteImages;
    bool freeBytesKnown = false;
    uint64_t freeBytes = 0;               // on the drive of imageRoot
    Array<String> systemDriveFolders;     // folders with large HarmonyOS data on the system drive
};

DoctorFacts CollectDoctorFacts(const Configuration& configuration, const ConfigurationEnvironment& environment, const Event* cancellation);
JsonValue BuildDoctorReport(const Configuration& configuration, const DoctorFacts& facts);
OwnedPointer<Tool> CreateEnvironmentDoctorTool();

}  // namespace HarmonyMcp
