#pragma once

#include "Adapters/ProjectModel.h"
#include "App/Configuration.h"
#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

// Loads the project named by the member "project" of the arguments (absolute path of the project directory).
// Without that member the only configured project root is used. writable: the project directory will be changed.
bool OpenProject(const JsonValue& arguments, const Configuration& configuration, bool writable, ProjectModel& project, String& problem);
// Reopen a previously resolved project, rejecting any change in its destination.
bool ReloadProject(const Configuration& configuration, const String& directory, bool writable, ProjectModel& project, String& problem);
// Checks that the programs of DevEco Studio exist and creates the cache directories. problem is a text for the user.
bool PrepareBuildEnvironment(const Configuration& configuration, String& problem);
JsonValue ArtifactsToJson(const Array<BuildArtifact>& artifacts, const String& kind);    // kind empty: every kind

}  // namespace HarmonyMcp
