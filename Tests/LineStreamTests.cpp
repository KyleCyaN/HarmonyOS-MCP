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

TEST_CASE(LineReaderAllowsExactLimitWithCrLf) {
    HANDLE input = nullptr;
    HANDLE writer = nullptr;
    REQUIRE(CreatePipe(&input, &writer, nullptr, 0));
    WriteAll(writer, "abcd\r\nabcde\r\nabcd\nabcd\r");
    CloseHandle(writer);
    LineReader reader(input, 4);
    String line;
    CHECK(reader.ReadLine(line) == LineStatus::Line && line == "abcd");
    CHECK(reader.ReadLine(line) == LineStatus::TooLong);
    CHECK(reader.ReadLine(line) == LineStatus::Line && line == "abcd");
    CHECK(reader.ReadLine(line) == LineStatus::TooLong);
    CloseHandle(input);
}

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

TEST_CASE(LineReaderAbortedReadDiscardsPartialLine) {
    struct Read {
        LineReader* input;
        String text;
        LineStatus result = LineStatus::End;
        static void Run(void* raw) {
            Read& self = *static_cast<Read*>(raw);
            self.result = self.input->ReadLine(self.text);
        }
    };
    Read read{};
    HANDLE input = nullptr;
    HANDLE writer = nullptr;
    REQUIRE(CreatePipe(&input, &writer, nullptr, 0));
    WriteAll(writer, "first\n{\"method\":\"tools/call\"}");
    LineReader reader(input);
    read.input = &reader;
    REQUIRE(reader.ReadLine(read.text) == LineStatus::Line);
    Thread worker;
    REQUIRE(worker.Start(Read::Run, &read));
    for (int i = 0; i < 100 && !worker.Wait(5); ++i) {
        CancelSynchronousIo(worker.Handle());
    }
    CloseHandle(writer);
    worker.Join();
    CloseHandle(input);
    CHECK(read.result == LineStatus::Failed);
    CHECK(read.text.IsEmpty());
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
