#pragma once

#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct DirectoryEntry {
    String name;
    bool isDirectory = false;
    bool isLink = false;                 // reparse point: symbolic link or junction
    uint64_t byteCount = 0;
    uint64_t modifiedTime = 0;           // FILETIME as one number
};

// systemError receives the GetLastError value on failure and 0 on success.
bool FileExists(const String& path);
bool DirectoryExists(const String& path);
bool CreateDirectories(const String& path, uint32_t& systemError);    // creates missing parents too; true when it already exists
bool ReadWholeFile(const String& path, size_t maximumBytes, String& content, uint32_t& systemError);
bool WriteWholeFile(const String& path, const String& content, uint32_t& systemError, bool overwrite = true);
// Creates a new file with exclusive access. The caller owns the returned
// handle even after a write failure, and can discard the exact file by handle.
bool CreateHeldFile(const String& path, const String& content, void*& handle, uint32_t& systemError);
bool ListDirectory(const String& path, Array<DirectoryEntry>& entries, uint32_t& systemError);   // without "." and "..", sorted by name
bool RemoveFile(const String& path, uint32_t& systemError);
bool RemoveEmptyDirectory(const String& path, uint32_t& systemError);
bool CopyWholeFile(const String& source, const String& target, uint32_t& systemError);   // replaces an existing target file
bool MovePath(const String& source, const String& target, uint32_t& systemError, bool overwrite = true);

}  // namespace HarmonyMcp
