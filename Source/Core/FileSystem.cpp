#include "Core/FileSystem.h"

#include "Core/Path.h"
#include "Core/WideString.h"

#include <process.h>
#include <string.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

// Invalid paths normalize to an empty text, which becomes an empty WideString.
WideString ToApiPath(const String& path) {
    return WideString(ExtendedPath(NormalizePath(path)));
}

// Owns one kernel or find handle and releases it when going out of scope.
struct SearchHandle {
    HANDLE handle = INVALID_HANDLE_VALUE;
    bool fromSearch = false;

    SearchHandle() noexcept = default;
    explicit SearchHandle(bool useFindClose) noexcept : fromSearch(useFindClose) {}
    SearchHandle(const SearchHandle&) = delete;
    SearchHandle& operator=(const SearchHandle&) = delete;

    ~SearchHandle() {
        Close();
    }

    bool IsValid() const noexcept {
        return handle != INVALID_HANDLE_VALUE;
    }

    void Close() noexcept {
        if (handle != INVALID_HANDLE_VALUE) {
            if (fromSearch) {
                FindClose(handle);
            } else {
                CloseHandle(handle);
            }
            handle = INVALID_HANDLE_VALUE;
        }
    }

    // Closes a kernel handle and keeps GetLastError available for the caller.
    bool CloseHandleAndReport() noexcept {
        bool closed = true;
        if (handle != INVALID_HANDLE_VALUE) {
            closed = CloseHandle(handle) != FALSE;
            handle = INVALID_HANDLE_VALUE;
        }
        return closed;
    }
};

bool IsDotName(const String& name) noexcept {
    return name == String(".") || name == String("..");
}

String WideNameToUtf8(const WIN32_FIND_DATAW& data) {
    size_t nameLength = 0;
    while (nameLength < MAX_PATH && data.cFileName[nameLength] != L'\0') {
        ++nameLength;
    }
    return WideToUtf8(data.cFileName, nameLength);
}

bool CreateDirectoryParents(const String& normalizedPath, uint32_t& systemError) {
    if (DirectoryExists(normalizedPath)) {
        systemError = 0;
        return true;
    }
    if (FileExists(normalizedPath)) {
        systemError = ERROR_ALREADY_EXISTS;
        return false;
    }
    const String parent = ParentOf(normalizedPath);
    if (!parent.IsEmpty()) {
        uint32_t parentError = 0;
        if (!CreateDirectoryParents(parent, parentError)) {
            systemError = parentError;
            return false;
        }
    }
    const WideString apiPath = ToApiPath(normalizedPath);
    if (apiPath.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    if (!CreateDirectoryW(apiPath.Data(), nullptr)) {
        const DWORD createError = GetLastError();
        if (createError == ERROR_ALREADY_EXISTS && DirectoryExists(normalizedPath)) {
            systemError = 0;
            return true;
        }
        systemError = static_cast<uint32_t>(createError);
        return false;
    }
    systemError = 0;
    return true;
}

}  // namespace

bool FileExists(const String& path) {
    const WideString apiPath = ToApiPath(path);
    if (apiPath.IsEmpty()) {
        return false;
    }
    const DWORD attributes = GetFileAttributesW(apiPath.Data());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool DirectoryExists(const String& path) {
    const WideString apiPath = ToApiPath(path);
    if (apiPath.IsEmpty()) {
        return false;
    }
    const DWORD attributes = GetFileAttributesW(apiPath.Data());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool CreateDirectories(const String& path, uint32_t& systemError) {
    const String normalized = NormalizePath(path);
    if (normalized.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    return CreateDirectoryParents(normalized, systemError);
}

bool ReadWholeFile(const String& path, size_t maximumBytes, String& content, uint32_t& systemError) {
    content.Clear();
    const WideString apiPath = ToApiPath(path);
    if (apiPath.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    SearchHandle fileHandle(false);
    fileHandle.handle = CreateFileW(
        apiPath.Data(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (!fileHandle.IsValid()) {
        systemError = static_cast<uint32_t>(GetLastError());
        return false;
    }
    LARGE_INTEGER fileSize;
    memset(&fileSize, 0, sizeof(fileSize));
    if (!GetFileSizeEx(fileHandle.handle, &fileSize)) {
        systemError = static_cast<uint32_t>(GetLastError());
        fileHandle.Close();
        return false;
    }
    if (fileSize.QuadPart < 0 || static_cast<uint64_t>(fileSize.QuadPart) > static_cast<uint64_t>(maximumBytes)) {
        systemError = ERROR_FILE_TOO_LARGE;
        fileHandle.Close();
        return false;
    }
    constexpr DWORD bufferSize = 64 * 1024;
    Array<char> buffer;
    buffer.Reserve(bufferSize);
    for (;;) {
        DWORD bytesRead = 0;
        if (!ReadFile(fileHandle.handle, buffer.Data(), bufferSize, &bytesRead, nullptr)) {
            systemError = static_cast<uint32_t>(GetLastError());
            content.Clear();
            fileHandle.Close();
            return false;
        }
        if (bytesRead == 0) {
            break;
        }
        const size_t readCount = static_cast<size_t>(bytesRead);
        if (content.Length() > maximumBytes || readCount > maximumBytes - content.Length()) {
            systemError = ERROR_FILE_TOO_LARGE;
            content.Clear();
            fileHandle.Close();
            return false;
        }
        content.Append(buffer.Data(), readCount);
    }
    fileHandle.Close();
    systemError = 0;
    return true;
}

bool CreateHeldFile(const String& path, const String& content, void*& handle, uint32_t& systemError) {
    handle = nullptr;
    const WideString native = ToApiPath(path);
    if (native.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    const HANDLE file = CreateFileW(native.Data(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        systemError = static_cast<uint32_t>(GetLastError());
        return false;
    }
    handle = file;
    uint32_t firstError = 0;
    const char* bytes = content.Data();
    const size_t totalBytes = content.Length();
    const size_t maximumChunk = 0x7FFFFFFFu;
    size_t writtenTotal = 0;
    while (writtenTotal < totalBytes) {
        const size_t remaining = totalBytes - writtenTotal;
        const DWORD chunk = static_cast<DWORD>(remaining > maximumChunk ? maximumChunk : remaining);
        DWORD writtenNow = 0;
        if (!WriteFile(file, bytes + writtenTotal, chunk, &writtenNow, nullptr)) {
            firstError = static_cast<uint32_t>(GetLastError());
            break;
        }
        if (writtenNow == 0) {
            firstError = ERROR_WRITE_FAULT;
            break;
        }
        writtenTotal += static_cast<size_t>(writtenNow);
    }
    if (firstError == 0) {
        if (!FlushFileBuffers(file)) {
            firstError = static_cast<uint32_t>(GetLastError());
        }
    }
    systemError = firstError;
    return firstError == 0;
}

bool WriteWholeFile(const String& path, const String& content, uint32_t& systemError, bool overwrite) {
    const String normalized = NormalizePath(path);
    if (normalized.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    static volatile long writeCounter = 0;
    const long sequentialNumber = InterlockedIncrement(&writeCounter);
    const String temporaryPath = normalized + String(".") + String::FromInteger(static_cast<int64_t>(_getpid()))
        + String("-") + String::FromInteger(static_cast<int64_t>(sequentialNumber)) + String(".tmp");
    const WideString apiPath = ToApiPath(normalized);
    const WideString apiTemporaryPath = ToApiPath(temporaryPath);
    if (apiPath.IsEmpty() || apiTemporaryPath.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    SearchHandle fileHandle(false);
    uint32_t firstError = 0;
    void* held = nullptr;
    if (!CreateHeldFile(temporaryPath, content, held, firstError) && held == nullptr) {
        systemError = firstError;
        return false;
    }
    fileHandle.handle = held;
    if (!fileHandle.CloseHandleAndReport()) {
        if (firstError == 0) {
            firstError = static_cast<uint32_t>(GetLastError());
        }
    }
    if (firstError == 0) {
        if (!MoveFileExW(apiTemporaryPath.Data(), apiPath.Data(),
                         (overwrite ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH)) {
            firstError = static_cast<uint32_t>(GetLastError());
        }
    }
    if (firstError != 0) {
        DeleteFileW(apiTemporaryPath.Data());
        systemError = firstError;
        return false;
    }
    systemError = 0;
    return true;
}

bool ListDirectory(const String& path, Array<DirectoryEntry>& entries, uint32_t& systemError) {
    entries.Clear();
    const String normalized = NormalizePath(path);
    if (normalized.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    const WideString apiSearch(JoinPath(ExtendedPath(normalized), String("*")));
    SearchHandle search(true);
    WIN32_FIND_DATAW findData;
    memset(&findData, 0, sizeof(findData));
    search.handle = FindFirstFileExW(apiSearch.Data(), FindExInfoBasic, &findData, FindExSearchNameMatch, nullptr, 0);
    if (!search.IsValid()) {
        const DWORD findError = GetLastError();
        if (findError == ERROR_FILE_NOT_FOUND || findError == ERROR_NO_MORE_FILES) {
            systemError = 0;
            return true;
        }
        systemError = static_cast<uint32_t>(findError);
        return false;
    }
    Array<WideString> sortKeys;
    for (;;) {
        const String entryName = WideNameToUtf8(findData);
        if (!IsDotName(entryName)) {
            DirectoryEntry entry;
            entry.name = entryName;
            entry.isDirectory = (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            entry.isLink = (findData.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            entry.byteCount = (static_cast<uint64_t>(findData.nFileSizeHigh) << 32) | static_cast<uint64_t>(findData.nFileSizeLow);
            entry.modifiedTime = (static_cast<uint64_t>(findData.ftLastWriteTime.dwHighDateTime) << 32)
                | static_cast<uint64_t>(findData.ftLastWriteTime.dwLowDateTime);
            entries.Push(entry);
            sortKeys.Push(WideString(entryName));
        }
        if (!FindNextFileW(search.handle, &findData)) {
            const DWORD nextError = GetLastError();
            if (nextError != ERROR_NO_MORE_FILES) {
                entries.Clear();
                systemError = static_cast<uint32_t>(nextError);
                return false;
            }
            break;
        }
    }
    search.Close();
    const size_t entryCount = entries.Count();
    for (size_t i = 1; i < entryCount; ++i) {
        const DirectoryEntry current = entries[i];
        const WideString currentKey = sortKeys[i];
        size_t j = i;
        while (j > 0) {
            const WideString& previousKey = sortKeys[j - 1];
            const int order = CompareStringOrdinal(previousKey.Data(), static_cast<int>(previousKey.Length()),
                                                   currentKey.Data(), static_cast<int>(currentKey.Length()), TRUE);
            if (order != CSTR_GREATER_THAN) {
                break;
            }
            entries[j] = entries[j - 1];
            sortKeys[j] = sortKeys[j - 1];
            --j;
        }
        entries[j] = current;
        sortKeys[j] = currentKey;
    }
    systemError = 0;
    return true;
}

bool RemoveFile(const String& path, uint32_t& systemError) {
    const WideString apiPath = ToApiPath(path);
    if (apiPath.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    if (!DeleteFileW(apiPath.Data())) {
        systemError = static_cast<uint32_t>(GetLastError());
        return false;
    }
    systemError = 0;
    return true;
}

bool RemoveEmptyDirectory(const String& path, uint32_t& systemError) {
    const WideString apiPath = ToApiPath(path);
    if (apiPath.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    if (!RemoveDirectoryW(apiPath.Data())) {
        systemError = static_cast<uint32_t>(GetLastError());
        return false;
    }
    systemError = 0;
    return true;
}

bool CopyWholeFile(const String& source, const String& target, uint32_t& systemError) {
    const WideString apiSource = ToApiPath(source);
    const WideString apiTarget = ToApiPath(target);
    if (apiSource.IsEmpty() || apiTarget.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    if (!CopyFileW(apiSource.Data(), apiTarget.Data(), FALSE)) {
        systemError = static_cast<uint32_t>(GetLastError());
        return false;
    }
    systemError = 0;
    return true;
}

bool MovePath(const String& source, const String& target, uint32_t& systemError, bool overwrite) {
    const WideString apiSource = ToApiPath(source);
    const WideString apiTarget = ToApiPath(target);
    if (apiSource.IsEmpty() || apiTarget.IsEmpty()) {
        systemError = ERROR_INVALID_NAME;
        return false;
    }
    if (!MoveFileExW(apiSource.Data(), apiTarget.Data(), (overwrite ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH)) {
        systemError = static_cast<uint32_t>(GetLastError());
        return false;
    }
    systemError = 0;
    return true;
}

}  // namespace HarmonyMcp
