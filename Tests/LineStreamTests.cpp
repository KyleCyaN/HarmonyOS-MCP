#include "TestFramework.h"

#include "Core/String.h"
#include "Mcp/LineStream.h"

#include <string.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

void WriteAll(HANDLE outputHandle, const char* text) {
    const size_t length = strlen(text);
    size_t writtenTotal = 0;
    while (writtenTotal < length) {
        DWORD written = 0;
        WriteFile(outputHandle, text + writtenTotal, static_cast<DWORD>(length - writtenTotal), &written, nullptr);
        if (written == 0) {
            return;
        }
        writtenTotal += static_cast<size_t>(written);
    }
}

}  // namespace

TEST_CASE(LineReaderSplitsLines) {
    HANDLE readHandle = nullptr;
    HANDLE writeHandle = nullptr;
    REQUIRE(CreatePipe(&readHandle, &writeHandle, nullptr, 0));
    WriteAll(writeHandle, "one\r\ntwo\n\nlast");
    CloseHandle(writeHandle);

    LineReader reader(readHandle, 32 * 1024 * 1024);
    String line;
    CHECK(reader.ReadLine(line) == LineStatus::Line);
    CHECK_TEXT(line.Data(), "one");
    CHECK(reader.ReadLine(line) == LineStatus::Line);
    CHECK_TEXT(line.Data(), "two");
    CHECK(reader.ReadLine(line) == LineStatus::Line);
    CHECK_TEXT(line.Data(), "");
    CHECK(reader.ReadLine(line) == LineStatus::Line);
    CHECK_TEXT(line.Data(), "last");
    CHECK(reader.ReadLine(line) == LineStatus::End);
    CHECK(reader.ReadLine(line) == LineStatus::End);

    CloseHandle(readHandle);
}

TEST_CASE(LineReaderLongLine) {
    HANDLE readHandle = nullptr;
    HANDLE writeHandle = nullptr;
    REQUIRE(CreatePipe(&readHandle, &writeHandle, nullptr, 0));
    WriteAll(writeHandle, "abcde\nab\n");
    CloseHandle(writeHandle);

    LineReader reader(readHandle, 4);
    String line;
    CHECK(reader.ReadLine(line) == LineStatus::TooLong);
    CHECK(reader.ReadLine(line) == LineStatus::Line);
    CHECK_TEXT(line.Data(), "ab");
    CHECK(reader.ReadLine(line) == LineStatus::End);

    CloseHandle(readHandle);
}

TEST_CASE(LineWriterWritesLine) {
    HANDLE readHandle = nullptr;
    HANDLE writeHandle = nullptr;
    REQUIRE(CreatePipe(&readHandle, &writeHandle, nullptr, 0));

    LineWriter writer(writeHandle);
    writer.WriteLine(String("hello"));
    CHECK(!writer.HasFailed());

    char received[16];
    memset(received, 0, sizeof(received));
    DWORD receivedCount = 0;
    REQUIRE(ReadFile(readHandle, received, 6, &receivedCount, nullptr));
    CHECK_INTEGER(receivedCount, 6);
    CHECK(memcmp(received, "hello\n", 6) == 0);

    CloseHandle(writeHandle);
    CloseHandle(readHandle);
}

TEST_CASE(LineWriterReportsFailure) {
    HANDLE readHandle = nullptr;
    HANDLE writeHandle = nullptr;
    REQUIRE(CreatePipe(&readHandle, &writeHandle, nullptr, 0));
    CloseHandle(readHandle);

    LineWriter writer(writeHandle);
    writer.WriteLine(String("hello"));
    CHECK(writer.HasFailed());

    CloseHandle(writeHandle);
}

}  // namespace HarmonyMcp
