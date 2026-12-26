#include "Mcp/LineStream.h"

#include <string.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

const size_t bufferSize = 64 * 1024;

}  // namespace

LineReader::LineReader(void* inputHandle, size_t maximumLineLength)
    : handle(inputHandle), maximumLength(maximumLineLength), bufferPosition(0), bufferLength(0), ended(false) {
    buffer.Reserve(bufferSize);
}

bool LineReader::FillBuffer() {
    DWORD received = 0;
    const BOOL read = ReadFile(static_cast<HANDLE>(handle), buffer.Data(), static_cast<DWORD>(bufferSize), &received, nullptr);
    if (!read || received == 0) {
        const DWORD error = read ? ERROR_SUCCESS : GetLastError();
        failed = !read && error != ERROR_BROKEN_PIPE && error != ERROR_HANDLE_EOF;
        ended = true;
        return false;
    }
    bufferPosition = 0;
    bufferLength = static_cast<size_t>(received);
    return true;
}

LineStatus LineReader::ReadLine(String& line) {
    line.Clear();
    bool tooLong = false;
    bool hasBytes = false;
    bool foundEnd = false;
    for (;;) {
        if (bufferPosition == bufferLength) {
            if (ended || !FillBuffer()) {
                if (failed) {
                    line.Clear();
                    return LineStatus::Failed;
                }
                if (!hasBytes) {
                    return LineStatus::End;
                }
                if (tooLong) {
                    return LineStatus::TooLong;
                }
                break;
            }
        }

        const char* start = buffer.Data() + bufferPosition;
        const size_t available = bufferLength - bufferPosition;
        const char* newline = static_cast<const char*>(memchr(start, '\n', available));
        size_t count = available;
        if (newline != nullptr) {
            count = static_cast<size_t>(newline - start);
        }

        if (!tooLong && line.Length() + count > maximumLength && line.Length() + count - 1 > maximumLength) {
            tooLong = true;
            line.Clear();
        }
        if (!tooLong) {
            line.Append(start, count);
        }
        hasBytes = true;

        if (newline != nullptr) {
            bufferPosition += count + 1;
            foundEnd = true;
            break;
        }
        bufferPosition += count;
    }

    if (tooLong) {
        return LineStatus::TooLong;
    }
    if (foundEnd && line.Length() > 0 && line[line.Length() - 1] == '\r') {
        line = line.Substring(0, line.Length() - 1);
    }
    if (line.Length() > maximumLength) {
        line.Clear();
        return LineStatus::TooLong;
    }
    return LineStatus::Line;
}

LineWriter::LineWriter(void* outputHandle) : handle(outputHandle) {
}

void LineWriter::WriteLine(const String& line) {
    if (failed.IsSignaled()) {
        return;
    }
    const char* data = line.Data();
    const size_t total = line.Length();
    size_t writtenTotal = 0;
    while (writtenTotal <= total) {
        DWORD written = 0;
        const size_t remaining = total - writtenTotal;
        // A synchronous pipe reports progress only after a whole write. Keep
        // the unit small so a slow reader can advance the shutdown watchdog.
        const DWORD chunk = remaining > 1024 ? 1024 : static_cast<DWORD>(remaining ? remaining : 1);
        if (!WriteFile(static_cast<HANDLE>(handle), remaining ? data + writtenTotal : "\n", chunk, &written, nullptr) || written == 0) {
            failed.Signal();
            return;
        }
        writtenTotal += static_cast<size_t>(written);
        InterlockedExchange64(&lastProgress, static_cast<int64_t>(GetTickCount64()));
    }
}

bool LineWriter::HasFailed() const noexcept {
    return failed.IsSignaled();
}

uint64_t LineWriter::LastProgress() const noexcept {
    return static_cast<uint64_t>(InterlockedCompareExchange64(&lastProgress, 0, 0));
}

}  // namespace HarmonyMcp
