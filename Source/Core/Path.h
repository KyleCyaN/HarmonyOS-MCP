#pragma once

#include "Core/String.h"

namespace HarmonyMcp {

// Absolute path with backslashes, "." and ".." resolved, no trailing backslash except for "X:\".
// Empty when the text is empty, has an embedded NUL, a device prefix (\\?\ or \\.\), one of <>"|?* or a colon that is not the drive colon.
String NormalizePath(const String& path);
// Adds the prefix for long paths (\\?\ or \\?\UNC\) when a normalized path has 240 bytes or more; otherwise returns it unchanged.
String ExtendedPath(const String& normalizedPath);
bool IsAbsolutePath(const String& path) noexcept;                      // "X:\..." , "X:/..." or "\\server\share..."
String JoinPath(const String& base, const String& relative);          // one backslash between both parts, no normalization
String FileNameOf(const String& path);                                // text after the last slash or backslash
String ParentOf(const String& path);                                  // "" when there is no parent; ParentOf("C:\a") is "C:\"
String ExtensionOf(const String& path);                               // with the dot, "" when the file name has none or starts with its only dot
bool SamePath(const String& left, const String& right);               // both normalized, ordinal comparison ignoring case
bool IsPathInside(const String& path, const String& directory);       // true for the directory itself and everything below it
// Follows symbolic links and junctions of the longest existing part and appends the missing rest. Empty on failure.
String ResolveRealPath(const String& path);
bool IsOnSystemDrive(const String& path);                             // same drive letter as the Windows directory

}  // namespace HarmonyMcp
