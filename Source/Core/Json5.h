#pragma once

#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

// Reads JSON5 (comments, trailing commas, single quotes, names without quotes, hexadecimal numbers).
// On failure output is null and error is filled. Comments are not kept.
bool ParseJson5(const String& text, JsonValue& output, JsonParseError& error);

}  // namespace HarmonyMcp
