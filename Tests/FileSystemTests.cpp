#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

// All scratch files live below this directory, relative to the build directory.
String ScratchPath(const char* name) {
    return JoinPath(NormalizePath(String("FileSystemScratch")), String(name));
}

void RemoveScratchFile(const String& path) {
    uint32_t removalError = 0;
    RemoveFile(path, removalError);
}

void RemoveScratchDirectory(const String& path) {
    uint32_t removalError = 0;
    RemoveEmptyDirectory(path, removalError);
}

}  // namespace

TEST_CASE(FileWriteReadReplace) {
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(ScratchPath(""), systemError));
    const String target = ScratchPath("WriteReadReplace.txt");

    REQUIRE(WriteWholeFile(target, String("first"), systemError));
    String content;
    REQUIRE(ReadWholeFile(target, 1024, content, systemError));
    CHECK_TEXT(content.Data(), "first");

    REQUIRE(WriteWholeFile(target, String("second"), systemError));
    REQUIRE(ReadWholeFile(target, 1024, content, systemError));
    CHECK_TEXT(content.Data(), "second");

    String binary;
    binary.AppendCharacter('a');
    binary.AppendCharacter('\0');
    binary.AppendCharacter('b');
    REQUIRE(WriteWholeFile(target, binary, systemError));
    REQUIRE(ReadWholeFile(target, 1024, content, systemError));
    CHECK_INTEGER(content.Length(), 3);
    CHECK_TEXT(content.Data(), "a");

    Array<DirectoryEntry> entries;
    REQUIRE(ListDirectory(ScratchPath(""), entries, systemError));
    const size_t entryCount = entries.Count();
    for (size_t i = 0; i < entryCount; ++i) {
        CHECK(!entries[i].name.EndsWith(String(".tmp")));
    }
    RemoveScratchFile(target);
    RemoveScratchDirectory(ScratchPath(""));
}

TEST_CASE(FileNoReplaceAtCommit) {
    uint32_t error = 0;
    REQUIRE(CreateDirectories(ScratchPath(""), error));
    const String target = ScratchPath("Original.txt");
    const String staged = ScratchPath("Pending.txt");
    REQUIRE(WriteWholeFile(target, "original", error));
    CHECK(!WriteWholeFile(target, "overwritten", error, false));
    REQUIRE(WriteWholeFile(staged, "second", error));
    CHECK(!MovePath(staged, target, error, false));
    CHECK(FileExists(staged));
    String content;
    REQUIRE(ReadWholeFile(target, 64, content, error));
    CHECK_TEXT(content.Data(), "original");
    RemoveScratchFile(staged);
    RemoveScratchFile(target);
}

TEST_CASE(FileReadLimit) {
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(ScratchPath(""), systemError));
    const String target = ScratchPath("ReadLimit.txt");
    REQUIRE(WriteWholeFile(target, String("0123456789"), systemError));

    String content("stale");
    CHECK(!ReadWholeFile(target, 5, content, systemError));
    CHECK_INTEGER(systemError, ERROR_FILE_TOO_LARGE);
    CHECK(content.IsEmpty());

    RemoveScratchFile(target);
    RemoveScratchDirectory(ScratchPath(""));
}

TEST_CASE(FileReadMissing) {
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(ScratchPath(""), systemError));
    const String missingPath = ScratchPath("NoSuchFileForRead.txt");
    String content;
    CHECK(!ReadWholeFile(missingPath, 1024, content, systemError));
    CHECK_INTEGER(systemError, ERROR_FILE_NOT_FOUND);
    RemoveScratchDirectory(ScratchPath(""));
}

TEST_CASE(DirectoryCreateNested) {
    uint32_t systemError = 0;
    const String nested = ScratchPath("one\\two");
    REQUIRE(CreateDirectories(nested, systemError));
    CHECK(DirectoryExists(nested));
    CHECK(CreateDirectories(nested, systemError));

    const String blocker = ScratchPath("one\\file.txt");
    REQUIRE(WriteWholeFile(blocker, String("content"), systemError));
    CHECK(!CreateDirectories(blocker, systemError));
    CHECK_INTEGER(systemError, ERROR_ALREADY_EXISTS);

    RemoveScratchFile(blocker);
    RemoveScratchDirectory(nested);
    RemoveScratchDirectory(ScratchPath("one"));
    RemoveScratchDirectory(ScratchPath(""));
}

TEST_CASE(DirectoryListSorted) {
    uint32_t systemError = 0;
    const String listDirectoryPath = ScratchPath("list");
    REQUIRE(CreateDirectories(listDirectoryPath, systemError));
    const String fileB = JoinPath(listDirectoryPath, String("b.txt"));
    const String fileA = JoinPath(listDirectoryPath, String("A.txt"));
    const String directoryC = JoinPath(listDirectoryPath, String("c"));
    REQUIRE(WriteWholeFile(fileB, String("bbb"), systemError));
    REQUIRE(WriteWholeFile(fileA, String("aa"), systemError));
    REQUIRE(CreateDirectories(directoryC, systemError));

    Array<DirectoryEntry> entries;
    REQUIRE(ListDirectory(listDirectoryPath, entries, systemError));
    REQUIRE(entries.Count() == 3);
    CHECK_TEXT(entries[0].name.Data(), "A.txt");
    CHECK_TEXT(entries[1].name.Data(), "b.txt");
    CHECK_TEXT(entries[2].name.Data(), "c");
    CHECK(entries[2].isDirectory);
    CHECK(!entries[0].isDirectory);
    CHECK_INTEGER(entries[1].byteCount, 3);

    RemoveScratchFile(fileB);
    RemoveScratchFile(fileA);
    RemoveScratchDirectory(directoryC);
    RemoveScratchDirectory(listDirectoryPath);
    RemoveScratchDirectory(ScratchPath(""));
}

TEST_CASE(FileUnicodeName) {
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(ScratchPath(""), systemError));
    const char* unicodeName = "\xE9\xB8\xBF\xE8\x92\x99" ".txt";
    const String target = ScratchPath(unicodeName);
    REQUIRE(WriteWholeFile(target, String("unicode"), systemError));
    CHECK(FileExists(target));
    REQUIRE(RemoveFile(target, systemError));
    CHECK(!FileExists(target));
    RemoveScratchDirectory(ScratchPath(""));
}

TEST_CASE(FileSystemCopy) {
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(ScratchPath(""), systemError));
    const String source = ScratchPath("CopySource.txt");
    const String target = ScratchPath("CopyTarget.txt");
    REQUIRE(WriteWholeFile(source, String("one"), systemError));
    REQUIRE(WriteWholeFile(target, String("two"), systemError));
    CHECK(CopyWholeFile(source, target, systemError));
    String content;
    REQUIRE(ReadWholeFile(target, 1024, content, systemError));
    CHECK_TEXT(content.Data(), "one");
    CHECK(FileExists(source));

    const String missingPath = ScratchPath("NoSuchFileForCopy.txt");
    CHECK(!CopyWholeFile(missingPath, target, systemError));
    CHECK(systemError != 0);

    RemoveScratchFile(source);
    RemoveScratchFile(target);
    RemoveScratchDirectory(ScratchPath(""));
}

TEST_CASE(FileSystemMove) {
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(ScratchPath(""), systemError));
    const String source = ScratchPath("MoveSource.txt");
    const String target = ScratchPath("MoveTarget.txt");
    REQUIRE(WriteWholeFile(source, String("moved"), systemError));
    CHECK(MovePath(source, target, systemError));
    CHECK(!FileExists(source));
    String content;
    REQUIRE(ReadWholeFile(target, 1024, content, systemError));
    CHECK_TEXT(content.Data(), "moved");

    const String replacement = ScratchPath("MoveReplacement.txt");
    REQUIRE(WriteWholeFile(replacement, String("replaced"), systemError));
    CHECK(MovePath(replacement, target, systemError));
    REQUIRE(ReadWholeFile(target, 1024, content, systemError));
    CHECK_TEXT(content.Data(), "replaced");

    const String missingPath = ScratchPath("NoSuchFileForMove.txt");
    CHECK(!MovePath(missingPath, target, systemError));
    CHECK(systemError != 0);

    RemoveScratchFile(target);
    RemoveScratchDirectory(ScratchPath(""));
}

}  // namespace HarmonyMcp
