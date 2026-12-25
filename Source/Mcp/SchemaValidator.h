#pragma once

#include "Core/Json.h"

namespace HarmonyMcp {

// Checks value against the supported subset of JSON Schema. On failure problem names the place and the reason.
bool ValidateJson(const JsonValue& schema, const JsonValue& value, String& problem);

}  // namespace HarmonyMcp
