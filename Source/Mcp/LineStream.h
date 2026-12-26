#pragma once

#include "Core/Array.h"
#include "Core/Thread.h"
#include "Mcp/Server.h"

namespace HarmonyMcp {

enum class LineStatus { Line, TooLong, End, Failed };

class LineReader {
public:
    explicit LineReader(void* inputHandle, size_t maximumLineLength = 32 * 1024 * 1024);
    LineReader(const LineReader&) = delete;
    LineReader& operator=(const LineReader&) = delete;
    LineStatus ReadLine(String& line);
private:
    bool FillBuffer();
    void* handle;
    size_t maximumLength;
    Array<char> buffer;              // reserved once, used through Data()
    size_t bufferPosition;
    size_t bufferLength;
    bool ended;
    bool failed = false;
};

class LineWriter : public MessageSink {
public:
    explicit LineWriter(void* outputHandle);
    void WriteLine(const String& line) override;
    bool HasFailed() const noexcept override;
    uint64_t LastProgress() const noexcept override;
private:
    void* handle;
    alignas(8) mutable volatile int64_t lastProgress = 0;
    Event failed;
};

}  // namespace HarmonyMcp
