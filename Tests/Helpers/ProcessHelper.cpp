// Test helper for RunProcess. Stand-alone: links nothing from the library.

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static HANDLE HelperOutputHandle() {
    return GetStdHandle(STD_OUTPUT_HANDLE);
}

static HANDLE HelperErrorHandle() {
    return GetStdHandle(STD_ERROR_HANDLE);
}

static void HelperWrite(HANDLE streamHandle, const char* bytes, DWORD byteCount) {
    DWORD written = 0;
    while (byteCount > 0) {
        if (!WriteFile(streamHandle, bytes, byteCount, &written, nullptr) || written == 0) {
            return;
        }
        bytes += written;
        byteCount -= written;
    }
}

static void HelperWriteWide(HANDLE streamHandle, const wchar_t* text, int unitCount) {
    if (unitCount <= 0) {
        return;
    }
    int byteCount = WideCharToMultiByte(CP_UTF8, 0, text, unitCount, nullptr, 0, nullptr, nullptr);
    if (byteCount <= 0) {
        return;
    }
    char* bytes = static_cast<char*>(malloc(static_cast<size_t>(byteCount)));
    if (bytes == nullptr) {
        return;
    }
    WideCharToMultiByte(CP_UTF8, 0, text, unitCount, bytes, byteCount, nullptr, nullptr);
    HelperWrite(streamHandle, bytes, static_cast<DWORD>(byteCount));
    free(bytes);
}

static void HelperWriteText(const char* text) {
    HelperWrite(HelperOutputHandle(), text, static_cast<DWORD>(strlen(text)));
}

static void HelperWriteLine(const char* text) {
    HelperWriteText(text);
    HelperWriteText("\n");
}

static void HelperWriteWideLine(const wchar_t* text) {
    HelperWriteWide(HelperOutputHandle(), text, static_cast<int>(wcslen(text)));
    HelperWriteText("\n");
}

static void HelperSleep(const wchar_t* text) {
    unsigned long milliseconds = wcstoul(text, nullptr, 10);
    if (milliseconds > 0) {
        Sleep(static_cast<DWORD>(milliseconds));
    }
}

static int HelperEcho(int argumentCount, wchar_t** arguments) {
    for (int i = 0; i < argumentCount; ++i) {
        HelperWriteWideLine(arguments[i]);
    }
    return 0;
}

static int HelperFlood(const wchar_t* text) {
    unsigned long long totalBytes = wcstoull(text, nullptr, 10);
    char block[4096];
    memset(block, 'x', sizeof(block));
    while (totalBytes > 0) {
        const size_t chunk = totalBytes < sizeof(block) ? static_cast<size_t>(totalBytes) : sizeof(block);
        HelperWrite(HelperOutputHandle(), block, static_cast<DWORD>(chunk));
        totalBytes -= chunk;
    }
    return 0;
}

static int HelperVariable(const wchar_t* name) {
    DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0) {
        HelperWriteLine("(missing)");
        return 0;
    }
    wchar_t* value = static_cast<wchar_t*>(malloc(static_cast<size_t>(required) * sizeof(wchar_t)));
    if (value == nullptr) {
        HelperWriteLine("(missing)");
        return 0;
    }
    DWORD length = GetEnvironmentVariableW(name, value, required);
    if (length == 0 || length >= required) {
        free(value);
        HelperWriteLine("(missing)");
        return 0;
    }
    HelperWriteWideLine(value);
    free(value);
    return 0;
}

static int HelperDirectory() {
    DWORD required = GetCurrentDirectoryW(0, nullptr);
    if (required == 0) {
        HelperWriteLine("(missing)");
        return 0;
    }
    wchar_t* buffer = static_cast<wchar_t*>(malloc(static_cast<size_t>(required) * sizeof(wchar_t)));
    if (buffer == nullptr) {
        HelperWriteLine("(missing)");
        return 0;
    }
    DWORD length = GetCurrentDirectoryW(required, buffer);
    if (length == 0 || length >= required) {
        free(buffer);
        HelperWriteLine("(missing)");
        return 0;
    }
    HelperWriteWideLine(buffer);
    free(buffer);
    return 0;
}

static int HelperInput() {
    HANDLE inputHandle = GetStdHandle(STD_INPUT_HANDLE);
    unsigned long long totalBytes = 0;
    char buffer[4096];
    for (;;) {
        DWORD received = 0;
        if (!ReadFile(inputHandle, buffer, sizeof(buffer), &received, nullptr) || received == 0) {
            break;
        }
        totalBytes += received;
    }
    char line[32];
    int length = snprintf(line, sizeof(line), "%llu", totalBytes);
    if (length > 0) {
        HelperWriteText(line);
    }
    HelperWriteText("\n");
    return 0;
}

static int HelperSpawn(const wchar_t* ownPath, const wchar_t* milliseconds) {
    wchar_t commandLine[1024];
    int length = _snwprintf(commandLine, sizeof(commandLine) / sizeof(commandLine[0]) - 1, L"\"%s\" sleep %s", ownPath, milliseconds);
    if (length <= 0 || length >= static_cast<int>(sizeof(commandLine) / sizeof(commandLine[0]))) {
        return 1;
    }
    commandLine[length] = L'\0';
    STARTUPINFOW startupInfo;
    memset(&startupInfo, 0, sizeof(startupInfo));
    startupInfo.cb = sizeof(startupInfo);
    PROCESS_INFORMATION processInformation;
    memset(&processInformation, 0, sizeof(processInformation));
    if (!CreateProcessW(ownPath, commandLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startupInfo, &processInformation)) {
        return 1;
    }
    CloseHandle(processInformation.hThread);
    CloseHandle(processInformation.hProcess);
    HelperWriteLine("spawned");
    return 0;
}

int wmain(int argumentCount, wchar_t** arguments) {
    if (argumentCount < 2) {
        return 99;
    }
    const wchar_t* mode = arguments[1];
    if (wcscmp(mode, L"signal") == 0 && argumentCount == 3) {
        const ULONG_PTR number = static_cast<ULONG_PTR>(wcstoull(arguments[2], nullptr, 10));
        return SetEvent(reinterpret_cast<HANDLE>(number)) ? 0 : 1;
    }
    if (wcscmp(mode, L"echo") == 0) {
        return HelperEcho(argumentCount - 2, arguments + 2);
    }
    if (wcscmp(mode, L"exit") == 0) {
        return argumentCount >= 3 ? static_cast<int>(wcstol(arguments[2], nullptr, 10)) : 99;
    }
    if (wcscmp(mode, L"sleep") == 0) {
        if (argumentCount >= 3) {
            HelperSleep(arguments[2]);
        }
        return 0;
    }
    if (wcscmp(mode, L"error") == 0) {
        if (argumentCount >= 3) {
            HelperWriteWide(HelperErrorHandle(), arguments[2], static_cast<int>(wcslen(arguments[2])));
        }
        return 3;
    }
    if (wcscmp(mode, L"flood") == 0) {
        return HelperFlood(argumentCount >= 3 ? arguments[2] : L"0");
    }
    if (wcscmp(mode, L"variable") == 0) {
        return HelperVariable(argumentCount >= 3 ? arguments[2] : L"");
    }
    if (wcscmp(mode, L"directory") == 0) {
        return HelperDirectory();
    }
    if (wcscmp(mode, L"input") == 0) {
        return HelperInput();
    }
    if (wcscmp(mode, L"spawn") == 0) {
        return HelperSpawn(arguments[0], argumentCount >= 3 ? arguments[2] : L"0");
    }
    return 99;
}
