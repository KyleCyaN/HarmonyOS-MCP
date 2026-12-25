#include "Core/Path.h"

#include "Core/Array.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

bool IsLetter(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

bool IsSeparator(char character) noexcept {
    return character == '\\' || character == '/';
}

// True for "\\?\" and "\\.\" prefixes; the slashes must already be backslashes.
bool HasDevicePrefix(const String& text) noexcept {
    if (text.Length() < 4) {
        return false;
    }
    const char* characters = text.Data();
    return characters[0] == '\\' && characters[1] == '\\' && (characters[2] == '?' || characters[2] == '.')
        && characters[3] == '\\';
}

bool EqualsOrdinalIgnoreCase(const wchar_t* left, size_t leftLength, const wchar_t* right, size_t rightLength) {
    return CompareStringOrdinal(left, static_cast<int>(leftLength), right, static_cast<int>(rightLength), TRUE)
        == CSTR_EQUAL;
}

String TrimTrailingBackslashes(const String& text) {
    size_t length = text.Length();
    while (length > 3 && text[length - 1] == '\\') {
        --length;
    }
    return text.Substring(0, length);
}

char UpperAsciiLetter(char character) noexcept {
    if (character >= 'a' && character <= 'z') {
        return static_cast<char>(character - 'a' + 'A');
    }
    return character;
}

}  // namespace

String NormalizePath(const String& path) {
    const size_t length = path.Length();
    if (length == 0) {
        return String();
    }
    const char* characters = path.Data();
    String text;
    text.Reserve(length);
    for (size_t i = 0; i < length; ++i) {
        const char character = characters[i];
        if (character == '\0') {
            return String();
        }
        // Only the drive colon, the one at index 1 after a letter, is allowed.
        if (character == ':' && !(i == 1 && IsLetter(characters[0]))) {
            return String();
        }
        if (character == '<' || character == '>' || character == '"' || character == '|' || character == '?'
            || character == '*') {
            return String();
        }
        text.AppendCharacter(character == '/' ? '\\' : character);
    }
    if (HasDevicePrefix(text)) {
        return String();
    }

    WideString widePath(text);
    const DWORD requiredLength = GetFullPathNameW(widePath.Data(), 0, nullptr, nullptr);
    if (requiredLength == 0) {
        return String();
    }
    Array<wchar_t> buffer;
    buffer.Reserve(static_cast<size_t>(requiredLength) + 1);
    const DWORD writtenLength = GetFullPathNameW(widePath.Data(), requiredLength, buffer.Data(), nullptr);
    if (writtenLength == 0 || writtenLength >= requiredLength) {
        return String();
    }
    const String fullPath = WideToUtf8(buffer.Data(), static_cast<size_t>(writtenLength));
    // Names like "NUL" turn into "\\.\NUL" only after the API call.
    if (HasDevicePrefix(fullPath)) {
        return String();
    }
    return TrimTrailingBackslashes(fullPath);
}

String ExtendedPath(const String& normalizedPath) {
    if (normalizedPath.Length() < 240) {
        return normalizedPath;
    }
    if (IsLetter(normalizedPath[0]) && normalizedPath[1] == ':') {
        return String("\\\\?\\") + normalizedPath;
    }
    if (normalizedPath[0] == '\\' && normalizedPath[1] == '\\') {
        return String("\\\\?\\UNC\\") + normalizedPath.Substring(2);
    }
    return normalizedPath;
}

bool IsAbsolutePath(const String& path) noexcept {
    if (path.Length() >= 3 && IsLetter(path[0]) && path[1] == ':' && IsSeparator(path[2])) {
        return true;
    }
    if (path.Length() >= 5 && IsSeparator(path[0]) && IsSeparator(path[1])) {
        if (IsSeparator(path[2]) || path[2] == '.' || path[2] == '?') {
            return false;
        }
        size_t position = 3;
        while (position < path.Length() && !IsSeparator(path[position])) {
            ++position;
        }
        return position + 1 < path.Length() && !IsSeparator(path[position + 1]);
    }
    return false;
}

String JoinPath(const String& base, const String& relative) {
    if (base.IsEmpty()) {
        return relative;
    }
    if (relative.IsEmpty()) {
        return base;
    }
    const size_t relativeLength = relative.Length();
    const char* relativeData = relative.Data();
    size_t start = 0;
    while (start < relativeLength && IsSeparator(relativeData[start])) {
        ++start;
    }
    const String tail = relative.Substring(start);
    if (tail.IsEmpty()) {
        return base;
    }
    const char lastCharacter = base[base.Length() - 1];
    if (lastCharacter == '\\' || lastCharacter == '/') {
        return base + tail;
    }
    return base + String("\\") + tail;
}

String FileNameOf(const String& path) {
    size_t length = path.Length();
    while (length > 0 && IsSeparator(path[length - 1])) {
        --length;
    }
    size_t position = length;
    while (position > 0 && !IsSeparator(path[position - 1])) {
        --position;
    }
    return path.Substring(position, length - position);
}

String ParentOf(const String& path) {
    size_t length = path.Length();
    while (length > 0 && IsSeparator(path[length - 1])) {
        --length;
    }
    size_t position = length;
    while (position > 0 && !IsSeparator(path[position - 1])) {
        --position;
    }
    if (position == 0) {
        return String();
    }
    while (position > 0 && IsSeparator(path[position - 1])) {
        --position;
    }
    if (position == 2 && IsLetter(path[0]) && path[1] == ':') {
        return path.Substring(0, 2) + String("\\");
    }
    return path.Substring(0, position);
}

String ExtensionOf(const String& path) {
    const String name = FileNameOf(path);
    const size_t dot = name.LastIndexOf('.');
    if (dot == String::notFound || dot + 1 >= name.Length()) {
        return String();
    }
    // A name like ".git" is not an extension.
    bool onlyDots = true;
    for (size_t i = 0; i < dot; ++i) {
        if (name[i] != '.') {
            onlyDots = false;
            break;
        }
    }
    if (onlyDots) {
        return String();
    }
    return name.Substring(dot);
}

bool SamePath(const String& left, const String& right) {
    const String normalizedLeft = NormalizePath(left);
    const String normalizedRight = NormalizePath(right);
    if (normalizedLeft.IsEmpty() || normalizedRight.IsEmpty()) {
        return false;
    }
    const WideString wideLeft(normalizedLeft);
    const WideString wideRight(normalizedRight);
    return EqualsOrdinalIgnoreCase(wideLeft.Data(), wideLeft.Length(), wideRight.Data(), wideRight.Length());
}

bool IsPathInside(const String& path, const String& directory) {
    const String normalizedPath = NormalizePath(path);
    const String normalizedDirectory = NormalizePath(directory);
    if (normalizedPath.IsEmpty() || normalizedDirectory.IsEmpty()) {
        return false;
    }
    const WideString widePath(normalizedPath);
    const WideString wideDirectory(normalizedDirectory);
    if (EqualsOrdinalIgnoreCase(widePath.Data(), widePath.Length(), wideDirectory.Data(), wideDirectory.Length())) {
        return true;
    }
    const size_t directoryLength = wideDirectory.Length();
    if (widePath.Length() <= directoryLength) {
        return false;
    }
    if (!EqualsOrdinalIgnoreCase(widePath.Data(), directoryLength, wideDirectory.Data(), directoryLength)) {
        return false;
    }
    // A root like "X:\" already ends with a separator; nothing else is needed.
    return wideDirectory.Data()[directoryLength - 1] == L'\\' || widePath.Data()[directoryLength] == L'\\';
}

String ResolveRealPath(const String& path) {
    String current = NormalizePath(path);
    String missingRest;
    for (;;) {
        const WideString wideCurrent(ExtendedPath(current));
        const HANDLE handle = CreateFileW(
            wideCurrent.Data(),
            0,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,
            nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            const DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
            const DWORD requiredLength = GetFinalPathNameByHandleW(handle, nullptr, 0, flags);
            if (requiredLength == 0) {
                CloseHandle(handle);
                return String();
            }
            Array<wchar_t> buffer;
            buffer.Reserve(static_cast<size_t>(requiredLength) + 1);
            const DWORD writtenLength = GetFinalPathNameByHandleW(handle, buffer.Data(), requiredLength, flags);
            const DWORD detailError = writtenLength == 0 ? GetLastError() : 0;
            CloseHandle(handle);
            if (writtenLength == 0 || detailError != 0 || writtenLength >= requiredLength) {
                return String();
            }
            String realPath = WideToUtf8(buffer.Data(), static_cast<size_t>(writtenLength));
            if (realPath.StartsWith(String("\\\\?\\UNC\\"))) {
                realPath = String("\\\\") + realPath.Substring(8);
            } else if (realPath.StartsWith(String("\\\\?\\"))) {
                realPath = realPath.Substring(4);
            }
            const String trimmed = TrimTrailingBackslashes(realPath);
            if (missingRest.IsEmpty()) {
                return trimmed;
            }
            return JoinPath(trimmed, missingRest);
        }
        const DWORD openError = GetLastError();
        if (openError != ERROR_FILE_NOT_FOUND && openError != ERROR_PATH_NOT_FOUND) {
            return String();
        }
        // The entry itself exists but cannot be followed: a link with a missing target.
        if (GetFileAttributesW(wideCurrent.Data()) != INVALID_FILE_ATTRIBUTES) {
            return String();
        }
        const String parent = ParentOf(current);
        if (parent.IsEmpty()) {
            return String();
        }
        const String name = FileNameOf(current);
        missingRest = missingRest.IsEmpty() ? name : JoinPath(name, missingRest);
        current = parent;
    }
}

bool IsOnSystemDrive(const String& path) {
    if (path.IsEmpty()) {
        return false;
    }
    String resolved = ResolveRealPath(path);
    if (resolved.IsEmpty()) {
        resolved = NormalizePath(path);
    }
    if (resolved.Length() < 2 || !IsLetter(resolved[0]) || resolved[1] != ':') {
        return false;
    }
    const size_t systemDirectoryCapacity = 32768;
    Array<wchar_t> systemDirectory;
    systemDirectory.Reserve(systemDirectoryCapacity);
    const UINT systemLength = GetSystemWindowsDirectoryW(systemDirectory.Data(), static_cast<DWORD>(systemDirectoryCapacity));
    if (systemLength == 0 || static_cast<size_t>(systemLength) >= systemDirectoryCapacity || systemLength < 2
        || systemDirectory[1] != L':') {
        return false;
    }
    const wchar_t systemLetter = systemDirectory[0] >= L'a' && systemDirectory[0] <= L'z'
                                     ? static_cast<wchar_t>(systemDirectory[0] - L'a' + L'A')
                                     : systemDirectory[0];
    return UpperAsciiLetter(resolved[0]) == systemLetter;
}

}  // namespace HarmonyMcp
