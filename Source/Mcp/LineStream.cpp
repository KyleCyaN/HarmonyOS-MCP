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
    if (!ReadFile(static_cast<HANDLE>(handle), buffer.Data(), static_cast<DWORD>(bufferSize), &received, nullptr) || received == 0) {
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

        if (!tooLong && line.Length() + count > maximumLength) {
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
    return LineStatus::Line;
}

LineWriter::LineWriter(void* outputHandle) : handle(outputHandle), failed(false) {
}

void LineWriter::WriteLine(const String& line) {
    MutexLock lock(mutex);
    if (failed) {
        return;
    }
    String output = line + String("\n");
    const char* data = output.Data();
    size_t total = output.Length();
    size_t writtenTotal = 0;
    while (writtenTotal < total) {
        DWORD written = 0;
        const size_t remaining = total - writtenTotal;
        if (!WriteFile(static_cast<HANDLE>(handle), data + writtenTotal, static_cast<DWORD>(remaining), &written, nullptr) || written == 0) {
            failed = true;
            return;
        }
        writtenTotal += static_cast<size_t>(written);
    }
}

bool LineWriter::HasFailed() const noexcept {
    MutexLock lock(mutex);
    return failed;
}

}  // namespace HarmonyMcp
