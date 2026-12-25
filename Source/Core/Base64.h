#pragma once

#include "Core/String.h"

namespace HarmonyMcp {

String EncodeBase64(const String& bytes);                       // one line, with padding
bool DecodeBase64(const String& text, String& bytes);           // skips spaces and line ends; false and empty bytes for invalid text

}  // namespace HarmonyMcp
