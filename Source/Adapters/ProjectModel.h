#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct TargetProducts {
    String target;
    Array<String> products;
};

struct ProjectModule {
    String name;
    String path;                        // absolute directory
    String type;                        // "entry", "feature", "shared", "har"; empty when module.json5 is missing
    String mainAbility;
    Array<String> deviceTypes;
    Array<String> abilities;
    Array<String> targets;
    Array<TargetProducts> targetProducts;   // explicit applyToProducts, keyed by target
    bool deliveryWithInstall = false;
    Array<String> permissions;
    bool hasNativeCode = false;         // externalNativeOptions in build-profile.json5
    Array<String> nativeArchitectures;  // abiFilters
};

struct ProjectProduct {
    String name;
    String bundleName;                  // optional override of AppScope/app.json5
    String signingConfig;               // empty: none
    String compatibleSdkVersion;
    String targetSdkVersion;
    String runtimeSystem;               // value of runtimeOS
};

struct ProjectModel {
    String directory;
    String bundleName;
    String versionName;
    int64_t versionCode = 0;
    String modelVersion;                // from hvigor/hvigor-config.json5
    Array<String> signingConfigs;
    Array<ProjectProduct> products;
    Array<ProjectModule> modules;
};

struct BuildArtifact {
    String path;
    String kind;                        // "hap", "hsp", "har" or "app"
    String module;                      // empty for "app"
    String target;
    bool isSigned = false;
    bool fresh = false;                 // created or rewritten in this invocation
    uint64_t byteCount = 0;
    uint64_t modifiedTime = 0;
    uint32_t volumeSerial = 0;
    uint64_t fileIndex = 0;
    uint64_t changeTime = 0;
};

// directory must be the directory with the project level build-profile.json5. False and a text for the user on failure.
bool LoadProject(const String& directory, ProjectModel& project, String& problem);
const ProjectModule* FindModule(const ProjectModel& project, const String& name) noexcept;   // nullptr when unknown
String ProductBundleName(const ProjectModel& project, const String& productName);
bool TargetsProduct(const ProjectModule& module, const String& target, const String& product);
// Returns file metadata from a single verified handle. When retained is supplied
// the caller owns that read handle, which denies writes and deletes until closed.
bool InspectArtifact(BuildArtifact& artifact, String& problem, void** retained = nullptr);
bool SameArtifact(const BuildArtifact& first, const BuildArtifact& second);
// Missing outputs are allowed. A failed or redirected scan returns false and no partial results.
bool FindBuildArtifacts(const ProjectModel& project, const String& productName, Array<BuildArtifact>& artifacts, String& problem);
Array<BuildArtifact> FindBuildArtifacts(const ProjectModel& project, const String& productName);
JsonValue ProjectToJson(const ProjectModel& project);

}  // namespace HarmonyMcp
