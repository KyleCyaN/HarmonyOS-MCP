#include "TestFramework.h"

#include "Core/Path.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

TEST_CASE(PathNormalize) {
    CHECK_TEXT(NormalizePath(String("C:/a/./b/../c/")).Data(), "C:\\a\\c");
    CHECK_TEXT(NormalizePath(String("C:\\")).Data(), "C:\\");
    CHECK(NormalizePath(String("")).IsEmpty());
    CHECK(NormalizePath(String("\\\\?\\C:\\a")).IsEmpty());
    CHECK(NormalizePath(String("\\\\.\\pipe\\x")).IsEmpty());
    CHECK(NormalizePath(String("C:\\a:b")).IsEmpty());
    CHECK(NormalizePath(String("C:\\a*b")).IsEmpty());
    CHECK(NormalizePath(String("C:\\a|b")).IsEmpty());
}

TEST_CASE(PathJoin) {
    CHECK_TEXT(JoinPath(String("C:\\a"), String("b")).Data(), "C:\\a\\b");
    CHECK_TEXT(JoinPath(String("C:\\a\\"), String("\\b")).Data(), "C:\\a\\b");
    CHECK_TEXT(JoinPath(String(""), String("b")).Data(), "b");
    CHECK_TEXT(JoinPath(String("C:\\a"), String("")).Data(), "C:\\a");
}

TEST_CASE(PathParts) {
    CHECK_TEXT(FileNameOf(String("C:\\a\\b.txt")).Data(), "b.txt");
    CHECK_TEXT(ParentOf(String("C:\\a\\b.txt")).Data(), "C:\\a");
    CHECK_TEXT(ParentOf(String("C:\\a")).Data(), "C:\\");
    CHECK_TEXT(ParentOf(String("C:\\")).Data(), "");
    CHECK_TEXT(ParentOf(String("C:\\a\\b\\")).Data(), "C:\\a");
    CHECK_TEXT(ParentOf(String("\\\\server\\share\\x")).Data(), "\\\\server\\share");
    CHECK_TEXT(ExtensionOf(String("C:\\a.b\\c.tar.gz")).Data(), ".gz");
    CHECK_TEXT(ExtensionOf(String("C:\\a.b\\c")).Data(), "");
    CHECK_TEXT(ExtensionOf(String("C:\\.git")).Data(), "");
}

TEST_CASE(PathAbsolute) {
    CHECK(IsAbsolutePath(String("C:\\a")));
    CHECK(IsAbsolutePath(String("c:/a")));
    CHECK(IsAbsolutePath(String("\\\\server\\share")));
    CHECK(!IsAbsolutePath(String("a\\b")));
    CHECK(!IsAbsolutePath(String("C:a")));
    CHECK(!IsAbsolutePath(String("\\a")));
    CHECK(!IsAbsolutePath(String("")));
    CHECK(!IsAbsolutePath(String("\\\\server")));
    CHECK(!IsAbsolutePath(String("\\\\server\\")));
    CHECK(!IsAbsolutePath(String("\\\\?\\C:\\a")));
}

TEST_CASE(PathInside) {
    CHECK(IsPathInside(String("C:\\Work\\a"), String("c:\\work")));
    CHECK(IsPathInside(String("C:\\Work"), String("C:\\Work")));
    CHECK(!IsPathInside(String("C:\\Workspace"), String("C:\\Work")));
    CHECK(!IsPathInside(String("C:\\Work\\..\\x"), String("C:\\Work")));
    CHECK(IsPathInside(String("C:\\a"), String("C:\\")));
}

TEST_CASE(PathRealMissing) {
    const String missingPath = JoinPath(NormalizePath(String(".")), String("NoSuchFolder\\file.txt"));
    const String resolved = ResolveRealPath(missingPath);
    CHECK(!resolved.IsEmpty());
    CHECK(resolved.EndsWith(String("\\NoSuchFolder\\file.txt")));
}

TEST_CASE(PathExtended) {
    CHECK_TEXT(ExtendedPath(String("C:\\a")).Data(), "C:\\a");
    CHECK(ExtendedPath(String()).IsEmpty());
    String longName;
    for (int i = 0; i < 240; ++i) {
        longName.AppendCharacter('a');
    }
    const String drivePath = String("C:\\") + longName;
    CHECK(ExtendedPath(drivePath) == String("\\\\?\\") + drivePath);
    const String sharePath = String("\\\\server\\share\\") + longName;
    CHECK(ExtendedPath(sharePath) == String("\\\\?\\UNC\\server\\share\\") + longName);
}

TEST_CASE(PathSystemDrive) {
    Array<wchar_t> systemDirectory;
    systemDirectory.Reserve(MAX_PATH);
    const UINT length = GetSystemWindowsDirectoryW(systemDirectory.Data(), MAX_PATH);
    REQUIRE(length > 0);
    const String systemDirectoryText = WideToUtf8(systemDirectory.Data(), static_cast<size_t>(length));
    CHECK(IsOnSystemDrive(systemDirectoryText));
    CHECK(!IsOnSystemDrive(String("\\\\server\\share")));
}

}  // namespace HarmonyMcp
