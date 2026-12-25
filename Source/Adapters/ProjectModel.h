#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct ProjectModule {
    String name;
    String path;                        // absolute directory
    String type;                        // "entry", "feature", "shared", "har"; empty when module.json5 is missing
    String mainAbility;
    Array<String> deviceTypes;
    Array<String> abilities;
    Array<String> targets;
    Array<String> permissions;
    bool hasNativeCode = false;         // externalNativeOptions in build-profile.json5
    Array<String> nativeArchitectures;  // abiFilters
};

struct ProjectProduct {
    String name;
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
    bool isSigned = false;
    uint64_t byteCount = 0;
    uint64_t modifiedTime = 0;
};

// directory must be the directory with the project level build-profile.json5. False and a text for the user on failure.
bool LoadProject(const String& directory, ProjectModel& project, String& problem);
const ProjectModule* FindModule(const ProjectModel& project, const String& name) noexcept;   // nullptr when unknown
Array<BuildArtifact> FindBuildArtifacts(const ProjectModel& project, const String& productName);
JsonValue ProjectToJson(const ProjectModel& project);

}  // namespace HarmonyMcp
