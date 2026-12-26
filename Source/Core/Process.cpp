#include "Core/Process.h"

#include "Core/WideString.h"
#include "Core/Thread.h"

#include <windows.h>
#include <string.h>

namespace HarmonyMcp {

namespace {

// Owns one kernel handle and closes it when going out of scope.
struct ScopedHandle {
    HANDLE handle = nullptr;

    ScopedHandle() noexcept = default;
    explicit ScopedHandle(HANDLE newHandle) noexcept : handle(newHandle) {}
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    ~ScopedHandle() {
        Close();
    }

    HANDLE Get() const noexcept {
        return handle;
    }

    void Close() noexcept {
        if (handle != nullptr) {
            CloseHandle(handle);
            handle = nullptr;
        }
    }

    explicit operator bool() const noexcept {
        return handle != nullptr;
    }
};

// Owns a PROC_THREAD_ATTRIBUTE_LIST allocated by InitializeProcThreadAttributeList.
struct AttributeListOwner {
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    bool initialized = false;

    explicit AttributeListOwner(SIZE_T byteCount) {
        list = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(AllocateMemory(byteCount));
        initialized = InitializeProcThreadAttributeList(list, 1, 0, &byteCount) != FALSE;
    }

    AttributeListOwner(const AttributeListOwner&) = delete;
    AttributeListOwner& operator=(const AttributeListOwner&) = delete;

    ~AttributeListOwner() {
        if (initialized) {
            DeleteProcThreadAttributeList(list);
        }
        FreeMemory(list);
    }

    LPPROC_THREAD_ATTRIBUTE_LIST Get() const noexcept {
        return list;
    }

    bool IsValid() const noexcept {
        return initialized;
    }
};

// Finds an embedded NUL byte in the bytes of text. Returns notFound when none exists.
size_t FindEmbeddedNul(const String& text) noexcept {
    const size_t length = text.Length();
    const char* bytes = text.Data();
    for (size_t i = 0; i < length; ++i) {
        if (bytes[i] == '\0') {
            return i;
        }
    }
    return String::notFound;
}

bool HasEmbeddedNul(const String& text) noexcept {
    return FindEmbeddedNul(text) != String::notFound;
}

// Compares a request environment name (case-insensitive) with a UTF-16 environment name.
bool NamesEqual(const String& name, const wchar_t* wideName, size_t wideLength) {
    WideString wideText(name);
    if (wideText.Length() != wideLength) {
        return false;
    }
    return CompareStringOrdinal(
               wideText.Data(), static_cast<int>(wideLength),
               wideName, static_cast<int>(wideLength), TRUE) == CSTR_EQUAL;
}

// Finds how many leading units of an environment entry form its name ("NAME=value").
size_t EnvironmentNameLength(const wchar_t* text, size_t length) noexcept {
    size_t searchStart = 0;
    if (length > 0 && text[0] == L'=') {
        searchStart = 1;
    }
    for (size_t i = searchStart; i < length; ++i) {
        if (text[i] == L'=') {
            return i;
        }
    }
    return length;
}

bool HasEnvironmentName(const ProcessRequest& request, const wchar_t* wideEntry, size_t entryLength) {
    const size_t nameLength = EnvironmentNameLength(wideEntry, entryLength);
    const size_t entryCount = request.environment.Count();
    for (size_t i = 0; i < entryCount; ++i) {
        if (NamesEqual(request.environment[i].name, wideEntry, nameLength)) {
            return true;
        }
    }
    return false;
}

// UTF-16 environment block: entries separated by single NULs, ended by a double NUL.
struct EnvironmentBlock {
    wchar_t* characters = nullptr;
    size_t capacity = 0;    // units including the double NUL terminator
    size_t used = 0;        // units including each entry's terminating NUL

    EnvironmentBlock() noexcept = default;
    EnvironmentBlock(const EnvironmentBlock&) = delete;
    EnvironmentBlock& operator=(const EnvironmentBlock&) = delete;

    ~EnvironmentBlock() {
        FreeMemory(characters);
    }

    const wchar_t* Data() const noexcept {
        return characters;
    }

    void Reserve(size_t minimumCapacity) {
        if (minimumCapacity <= capacity) {
            return;
        }
        size_t newCapacity = capacity == 0 ? 512 : capacity * 2;
        while (newCapacity < minimumCapacity) {
            newCapacity *= 2;
        }
        wchar_t* fresh = static_cast<wchar_t*>(AllocateMemory(newCapacity * sizeof(wchar_t)));
        memset(fresh, 0, newCapacity * sizeof(wchar_t));
        if (used > 0) {
            memcpy(fresh, characters, used * sizeof(wchar_t));
        }
        FreeMemory(characters);
        characters = fresh;
        capacity = newCapacity;
    }

    void Append(const wchar_t* text, size_t length) {
        Reserve(used + length + 1 + 1);
        memcpy(characters + used, text, length * sizeof(wchar_t));
        used += length;
        characters[used] = L'\0';
        ++used;
        characters[used] = L'\0';
    }
};

void BuildEnvironmentBlock(const ProcessRequest& request, EnvironmentBlock& block) {
    block.Reserve(512);
    wchar_t* inherited = GetEnvironmentStringsW();
    if (inherited != nullptr) {
        const wchar_t* cursor = inherited;
        while (*cursor != L'\0') {
            const wchar_t* entry = cursor;
            size_t length = 0;
            while (entry[length] != L'\0') {
                ++length;
            }
            if (!HasEnvironmentName(request, entry, length)) {
                block.Append(entry, length);
            }
            cursor = entry + length + 1;
        }
        FreeEnvironmentStringsW(inherited);
    }

    const size_t entryCount = request.environment.Count();
    for (size_t i = 0; i < entryCount; ++i) {
        const EnvironmentEntry& environmentEntry = request.environment[i];
        const String combined = environmentEntry.name + String("=") + environmentEntry.value;
        WideString wideEntry(combined);
        block.Append(wideEntry.Data(), wideEntry.Length());
    }
}

struct ReaderContext {
    HANDLE pipe = nullptr;
    String* target = nullptr;
    size_t limit = 0;
    bool* truncated = nullptr;
    volatile long stopRequested = 0;
};

void ReaderThreadFunction(void* rawContext) {
    ReaderContext* context = static_cast<ReaderContext*>(rawContext);
    char* buffer = static_cast<char*>(AllocateMemory(64 * 1024));
    for (;;) {
        if (InterlockedCompareExchange(&context->stopRequested, 0, 0) != 0) {
            break;
        }
        DWORD received = 0;
        if (!ReadFile(context->pipe, buffer, static_cast<DWORD>(64 * 1024), &received, nullptr)) {
            const DWORD error = GetLastError();
            if (error != ERROR_BROKEN_PIPE && error != ERROR_HANDLE_EOF) {
                *context->truncated = true;
            }
            break;
        }
        if (received == 0) {
            break;
        }
        const size_t receivedCount = static_cast<size_t>(received);
        const size_t current = context->target->Length();
        if (current < context->limit) {
            size_t available = context->limit - current;
            if (receivedCount < available) {
                available = receivedCount;
            }
            context->target->Append(buffer, available);
        }
        if (current + receivedCount > context->limit) {
            *context->truncated = true;
        }
    }
    FreeMemory(buffer);
}

}  // namespace

String BuildCommandLine(const String& program, const Array<String>& arguments) {
    String commandLine;
    commandLine.AppendCharacter('"');
    commandLine.Append(program.Data(), program.Length());
    commandLine.AppendCharacter('"');
    const size_t argumentCount = arguments.Count();
    for (size_t i = 0; i < argumentCount; ++i) {
        const String& argument = arguments[i];
        commandLine.AppendCharacter(' ');
        bool needsQuotes = argument.IsEmpty();
        if (!needsQuotes) {
            const size_t length = argument.Length();
            const char* text = argument.Data();
            for (size_t j = 0; j < length; ++j) {
                const char character = text[j];
                if (character == ' ' || character == '\t' || character == '\n' || character == '\v' || character == '"') {
                    needsQuotes = true;
                    break;
                }
            }
        }
        if (!needsQuotes) {
            commandLine.Append(argument.Data(), argument.Length());
            continue;
        }
        commandLine.AppendCharacter('"');
        const size_t length = argument.Length();
        const char* text = argument.Data();
        size_t backslashCount = 0;
        for (size_t j = 0; j < length; ++j) {
            const char character = text[j];
            if (character == '\\') {
                ++backslashCount;
                continue;
            }
            if (character == '"') {
                for (size_t k = 0; k < backslashCount * 2 + 1; ++k) {
                    commandLine.AppendCharacter('\\');
                }
                commandLine.AppendCharacter('"');
            } else {
                for (size_t k = 0; k < backslashCount; ++k) {
                    commandLine.AppendCharacter('\\');
                }
                commandLine.AppendCharacter(character);
            }
            backslashCount = 0;
        }
        for (size_t k = 0; k < backslashCount * 2; ++k) {
            commandLine.AppendCharacter('\\');
        }
        commandLine.AppendCharacter('"');
    }
    return commandLine;
}

String DescribeSystemError(uint32_t systemError) {
    wchar_t* message = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD length = FormatMessageW(flags, nullptr, static_cast<DWORD>(systemError), 0, reinterpret_cast<wchar_t*>(&message), 0, nullptr);
    if (length == 0 || message == nullptr) {
        if (message != nullptr) {
            LocalFree(message);
        }
        return String("error ") + String::FromInteger(static_cast<int64_t>(systemError));
    }
    String text = WideToUtf8(message, static_cast<size_t>(length));
    LocalFree(message);
    return text.Trim();
}

ProcessResult RunProcess(const ProcessRequest& request) {
    ProcessResult result;
    result.status = ProcessStatus::StartFailed;
    const uint64_t startTick = GetTickCount64();
    bool outputTruncated = false;
    bool errorTruncated = false;

    if (request.program.IsEmpty()) {
        result.systemError = ERROR_FILE_NOT_FOUND;
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }
    if (request.cancelEvent != nullptr && WaitForSingleObject(static_cast<HANDLE>(request.cancelEvent), 0) == WAIT_OBJECT_0) {
        result.status = ProcessStatus::Cancelled;
        return result;
    }
    const size_t argumentCount = request.arguments.Count();
    bool invalidParameter = HasEmbeddedNul(request.program) || HasEmbeddedNul(request.workingDirectory);
    for (size_t i = 0; i < argumentCount; ++i) {
        if (HasEmbeddedNul(request.arguments[i])) {
            invalidParameter = true;
        }
    }
    const size_t environmentCount = request.environment.Count();
    for (size_t i = 0; i < environmentCount; ++i) {
        if (HasEmbeddedNul(request.environment[i].name) || HasEmbeddedNul(request.environment[i].value)) {
            invalidParameter = true;
        }
    }
    if (invalidParameter) {
        result.systemError = ERROR_INVALID_PARAMETER;
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }

    // Child stdin is NUL so the child never inherits our own standard handles.
    HANDLE nullInputHandle = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    ScopedHandle nullInput(nullInputHandle == INVALID_HANDLE_VALUE ? nullptr : nullInputHandle);
    if (!nullInput) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }
    if (!SetHandleInformation(nullInput.Get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }

    ScopedHandle outputRead;
    ScopedHandle outputWrite;
    if (!CreatePipe(&outputRead.handle, &outputWrite.handle, nullptr, 0)) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }
    if (!SetHandleInformation(outputRead.Get(), HANDLE_FLAG_INHERIT, 0)
        || !SetHandleInformation(outputWrite.Get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }

    ScopedHandle errorRead;
    ScopedHandle errorWrite;
    if (!CreatePipe(&errorRead.handle, &errorWrite.handle, nullptr, 0)) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }
    if (!SetHandleInformation(errorRead.Get(), HANDLE_FLAG_INHERIT, 0)
        || !SetHandleInformation(errorWrite.Get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }

    Array<HANDLE> inheritedHandles;
    inheritedHandles.Push(nullInput.Get());
    inheritedHandles.Push(outputWrite.Get());
    inheritedHandles.Push(errorWrite.Get());
    for (HANDLE handle : request.inheritedHandles) {
        DWORD flags = 0;
        if (request.keepChildrenAlive || !GetHandleInformation(handle, &flags) || !(flags & HANDLE_FLAG_INHERIT)) {
            result.systemError = ERROR_INVALID_HANDLE;
            return result;
        }
        inheritedHandles.Push(handle);
    }

    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    AttributeListOwner attributeList(attributeSize);
    if (!attributeList.IsValid()) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }
    if (!UpdateProcThreadAttribute(attributeList.Get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   inheritedHandles.Data(), inheritedHandles.Count() * sizeof(HANDLE), nullptr, nullptr)) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }

    EnvironmentBlock environmentBlock;
    if (environmentCount > 0) {
        BuildEnvironmentBlock(request, environmentBlock);
    }

    WideString wideProgram(request.program);
    WideString wideWorkingDirectory(request.workingDirectory);
    const String commandLineText = BuildCommandLine(request.program, request.arguments);
    WideString wideCommandLine(commandLineText);

    STARTUPINFOEXW startupInfo;
    memset(&startupInfo, 0, sizeof(startupInfo));
    startupInfo.StartupInfo.cb = sizeof(startupInfo);
    startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfo.StartupInfo.hStdInput = nullInput.Get();
    startupInfo.StartupInfo.hStdOutput = outputWrite.Get();
    startupInfo.StartupInfo.hStdError = errorWrite.Get();
    startupInfo.lpAttributeList = attributeList.Get();

    ScopedHandle job;
    if (!request.keepChildrenAlive) {
        job.handle = CreateJobObjectW(nullptr, nullptr);
        if (!job) {
            result.systemError = GetLastError();
            result.elapsedMilliseconds = GetTickCount64() - startTick;
            return result;
        }
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jobLimits;
        memset(&jobLimits, 0, sizeof(jobLimits));
        jobLimits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job.Get(), JobObjectExtendedLimitInformation, &jobLimits, sizeof(jobLimits))) {
            result.systemError = GetLastError();
            result.elapsedMilliseconds = GetTickCount64() - startTick;
            return result;
        }
    }

    PROCESS_INFORMATION processInformation;
    memset(&processInformation, 0, sizeof(processInformation));
    const DWORD creationFlags = CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT;
    LPVOID environmentPointer = environmentCount > 0 ? static_cast<LPVOID>(const_cast<wchar_t*>(environmentBlock.Data())) : nullptr;
    LPCWSTR workingDirectoryPointer = wideWorkingDirectory.IsEmpty() ? nullptr : wideWorkingDirectory.Data();
    const BOOL created = CreateProcessW(
        wideProgram.Data(),
        wideCommandLine.MutableData(),
        nullptr,
        nullptr,
        TRUE,
        creationFlags,
        environmentPointer,
        workingDirectoryPointer,
        &startupInfo.StartupInfo,
        &processInformation);
    if (!created) {
        result.systemError = GetLastError();
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }

    ScopedHandle process(processInformation.hProcess);
    ScopedHandle mainThread(processInformation.hThread);

    if (job && !AssignProcessToJobObject(job.Get(), process.Get())) {
        result.systemError = GetLastError();
        TerminateProcess(process.Get(), 1);
        WaitForSingleObject(process.Get(), 5000);
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }
    // The child has its own copies; close ours before reading, otherwise the pipes never end.
    nullInput.Close();
    outputWrite.Close();
    errorWrite.Close();

    ReaderContext outputContext;
    outputContext.pipe = outputRead.Get();
    outputContext.target = &result.output;
    outputContext.limit = request.maximumOutputBytes;
    outputContext.truncated = &outputTruncated;
    ReaderContext errorContext;
    errorContext.pipe = errorRead.Get();
    errorContext.target = &result.errorOutput;
    errorContext.limit = request.maximumOutputBytes;
    errorContext.truncated = &errorTruncated;

    Thread outputReader;
    Thread errorReader;
    uint32_t startError = 0;
    if (!outputReader.Start(ReaderThreadFunction, &outputContext) || !errorReader.Start(ReaderThreadFunction, &errorContext)) {
        startError = ERROR_NO_SYSTEM_RESOURCES;
    } else if (request.cancelEvent != nullptr && WaitForSingleObject(static_cast<HANDLE>(request.cancelEvent), 0) == WAIT_OBJECT_0) {
        result.status = ProcessStatus::Cancelled;
        startError = ERROR_CANCELLED;
    } else if (ResumeThread(mainThread.Get()) == static_cast<DWORD>(-1)) {
        startError = GetLastError();
    }
    mainThread.Close();
    if (startError != 0) {
        // The child is still suspended, so ending it closes the last write ends and both readers finish.
        TerminateProcess(process.Get(), 1);
        WaitForSingleObject(process.Get(), 5000);
        outputReader.Join();
        errorReader.Join();
        result.systemError = startError;
        result.elapsedMilliseconds = GetTickCount64() - startTick;
        return result;
    }

    result.started = true;
    HANDLE waitHandles[2];
    DWORD waitCount = 1;
    waitHandles[0] = process.Get();
    if (request.cancelEvent != nullptr) {
        waitHandles[1] = static_cast<HANDLE>(request.cancelEvent);
        waitCount = 2;
    }
    const auto remaining = [&request, startTick](DWORD maximum) {
        if (!request.timeoutMilliseconds) {
            return maximum;
        }
        const uint64_t elapsed = GetTickCount64() - startTick;
        const DWORD left = elapsed >= request.timeoutMilliseconds ? 0 : static_cast<DWORD>(request.timeoutMilliseconds - elapsed);
        return left < maximum ? left : maximum;
    };
    const DWORD timeout = remaining(INFINITE);
    const DWORD waitResult = WaitForMultipleObjects(waitCount, waitHandles, FALSE, timeout);
    if (waitResult == WAIT_OBJECT_0) {
        result.status = ProcessStatus::Completed;
    } else if (waitResult == WAIT_OBJECT_0 + 1) {
        result.status = ProcessStatus::Cancelled;
    } else {
        result.status = ProcessStatus::TimedOut;
    }
    if (result.status != ProcessStatus::Completed) {
        if (job) {
            TerminateJobObject(job.Get(), 1);
        } else {
            TerminateProcess(process.Get(), 1);
        }
        WaitForSingleObject(process.Get(), remaining(1000));
    }

    // Kill grandchildren that would keep the pipe write ends open.
    if (!request.keepChildrenAlive && job) {
        TerminateJobObject(job.Get(), 1);
    }

    // The program has ended; only a surviving grandchild can still hold the pipes. Both readers share one limit.
    const uint64_t drainStartTick = GetTickCount64();
    const uint32_t drainLimitMilliseconds = remaining(result.status == ProcessStatus::Completed ? 2000 : 200);
    if (!outputReader.Wait(drainLimitMilliseconds)) {
        result.outputTruncated = true;
        InterlockedExchange(&outputContext.stopRequested, 1);
        while (!outputReader.Wait(50)) {
            CancelSynchronousIo(static_cast<HANDLE>(outputReader.Handle()));
        }
    }
    const uint64_t drainElapsed = GetTickCount64() - drainStartTick;
    const uint32_t drainRemaining = drainElapsed >= drainLimitMilliseconds ? 0 : static_cast<uint32_t>(drainLimitMilliseconds - drainElapsed);
    if (!errorReader.Wait(drainRemaining)) {
        result.outputTruncated = true;
        InterlockedExchange(&errorContext.stopRequested, 1);
        while (!errorReader.Wait(50)) {
            CancelSynchronousIo(static_cast<HANDLE>(errorReader.Handle()));
        }
    }
    outputReader.Join();
    errorReader.Join();
    result.outputTruncated = result.outputTruncated || outputTruncated || errorTruncated;

    if (result.status == ProcessStatus::Completed) {
        DWORD exitCode = 0;
        if (GetExitCodeProcess(process.Get(), &exitCode)) {
            result.exitCode = exitCode;
        } else {
            result.systemError = GetLastError();
            result.status = ProcessStatus::StartFailed;
        }
    }
    result.elapsedMilliseconds = GetTickCount64() - startTick;
    return result;
}

DetachedResult StartDetachedProcess(const ProcessRequest& request, uint32_t observeMilliseconds) {
    if (!request.inheritedHandles.IsEmpty()) {
        DetachedResult rejected;
        rejected.systemError = ERROR_INVALID_PARAMETER;
        return rejected;
    }
    DetachedResult result;
    if (request.cancelEvent != nullptr && WaitForSingleObject(static_cast<HANDLE>(request.cancelEvent), 0) == WAIT_OBJECT_0) {
        result.systemError = ERROR_CANCELLED;
        return result;
    }

    if (request.program.IsEmpty()) {
        result.systemError = ERROR_FILE_NOT_FOUND;
        return result;
    }
    bool invalidParameter = HasEmbeddedNul(request.program) || HasEmbeddedNul(request.workingDirectory);
    const size_t argumentCount = request.arguments.Count();
    for (size_t i = 0; i < argumentCount; ++i) {
        if (HasEmbeddedNul(request.arguments[i])) {
            invalidParameter = true;
        }
    }
    const size_t environmentCount = request.environment.Count();
    for (size_t i = 0; i < environmentCount; ++i) {
        if (HasEmbeddedNul(request.environment[i].name) || HasEmbeddedNul(request.environment[i].value)) {
            invalidParameter = true;
        }
    }
    if (invalidParameter) {
        result.systemError = ERROR_INVALID_PARAMETER;
        return result;
    }

    // stdin is NUL so the program never inherits our own standard handles.
    HANDLE nullInputHandle = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    ScopedHandle nullInput(nullInputHandle == INVALID_HANDLE_VALUE ? nullptr : nullInputHandle);
    if (!nullInput) {
        result.systemError = GetLastError();
        return result;
    }
    if (!SetHandleInformation(nullInput.Get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
        result.systemError = GetLastError();
        return result;
    }

    // Output is discarded: stdout and stderr point at NUL.
    HANDLE nullOutputHandle = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    ScopedHandle nullOutput(nullOutputHandle == INVALID_HANDLE_VALUE ? nullptr : nullOutputHandle);
    if (!nullOutput) {
        result.systemError = GetLastError();
        return result;
    }
    if (!SetHandleInformation(nullOutput.Get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
        result.systemError = GetLastError();
        return result;
    }

    HANDLE inheritedHandles[2];
    inheritedHandles[0] = nullInput.Get();
    inheritedHandles[1] = nullOutput.Get();

    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    AttributeListOwner attributeList(attributeSize);
    if (!attributeList.IsValid()) {
        result.systemError = GetLastError();
        return result;
    }
    if (!UpdateProcThreadAttribute(attributeList.Get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   inheritedHandles, sizeof(inheritedHandles), nullptr, nullptr)) {
        result.systemError = GetLastError();
        return result;
    }

    EnvironmentBlock environmentBlock;
    if (environmentCount > 0) {
        BuildEnvironmentBlock(request, environmentBlock);
    }

    WideString wideProgram(request.program);
    WideString wideWorkingDirectory(request.workingDirectory);
    const String commandLineText = BuildCommandLine(request.program, request.arguments);

    STARTUPINFOEXW startupInfo;
    memset(&startupInfo, 0, sizeof(startupInfo));
    startupInfo.StartupInfo.cb = sizeof(startupInfo);
    startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfo.StartupInfo.hStdInput = nullInput.Get();
    startupInfo.StartupInfo.hStdOutput = nullOutput.Get();
    startupInfo.StartupInfo.hStdError = nullOutput.Get();
    startupInfo.lpAttributeList = attributeList.Get();

    // CreateProcessW may modify the command line buffer, so recreate it for the retry.
    WideString mutableCommandLine(commandLineText);
    const DWORD baseFlags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT;
    LPVOID environmentPointer = environmentCount > 0 ? static_cast<LPVOID>(const_cast<wchar_t*>(environmentBlock.Data())) : nullptr;
    LPCWSTR workingDirectoryPointer = wideWorkingDirectory.IsEmpty() ? nullptr : wideWorkingDirectory.Data();
    PROCESS_INFORMATION processInformation;
    memset(&processInformation, 0, sizeof(processInformation));
    BOOL created = CreateProcessW(
        wideProgram.Data(),
        mutableCommandLine.MutableData(),
        nullptr,
        nullptr,
        TRUE,
        baseFlags | CREATE_BREAKAWAY_FROM_JOB,
        environmentPointer,
        workingDirectoryPointer,
        &startupInfo.StartupInfo,
        &processInformation);
    if (!created) {
        const DWORD createError = GetLastError();
        if (createError == ERROR_ACCESS_DENIED) {
            // A job without JOB_OBJECT_LIMIT_BREAKAWAY_OK rejects CREATE_BREAKAWAY_FROM_JOB.
            WideString retryCommandLine(commandLineText);
            created = CreateProcessW(
                wideProgram.Data(),
                retryCommandLine.MutableData(),
                nullptr,
                nullptr,
                TRUE,
                baseFlags,
                environmentPointer,
                workingDirectoryPointer,
                &startupInfo.StartupInfo,
                &processInformation);
            if (!created) {
                result.systemError = GetLastError();
                return result;
            }
        } else {
            result.systemError = createError;
            return result;
        }
    }

    ScopedHandle process(processInformation.hProcess);
    ScopedHandle mainThread(processInformation.hThread);
    mainThread.Close();

    result.started = true;
    result.processIdentifier = processInformation.dwProcessId;

    if (observeMilliseconds > 0) {
        HANDLE waitHandles[2];
        DWORD waitCount = 1;
        waitHandles[0] = process.Get();
        if (request.cancelEvent != nullptr) {
            waitHandles[1] = static_cast<HANDLE>(request.cancelEvent);
            waitCount = 2;
        }
        const DWORD waitResult = WaitForMultipleObjects(waitCount, waitHandles, FALSE, static_cast<DWORD>(observeMilliseconds));
        if (waitResult == WAIT_OBJECT_0) {
            result.exitedEarly = true;
            DWORD exitCode = 0;
            if (GetExitCodeProcess(process.Get(), &exitCode)) {
                result.exitCode = exitCode;
            }
        }
    }
    return result;
}

}  // namespace HarmonyMcp
