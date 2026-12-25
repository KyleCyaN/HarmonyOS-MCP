#include "Core/PortOwner.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shellapi.h>
#include <string.h>

#include "Core/WideString.h"

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

namespace HarmonyMcp {

namespace {

constexpr int maximumTableRetries = 4;
constexpr ULONG processCommandLineInformation = 60;
constexpr size_t commandLineBufferBytes = 70000;

void ResizeBuffer(Array<uint64_t>& buffer, ULONG byteCount) {
    // uint64_t units keep the buffer aligned for the API tables.
    const size_t unitCount = static_cast<size_t>(byteCount) / sizeof(uint64_t) + 1;
    buffer.Clear();
    buffer.Reserve(unitCount);
    while (buffer.Count() < unitCount) {
        buffer.Push(static_cast<uint64_t>(0));
    }
    memset(buffer.Data(), 0, buffer.Count() * sizeof(uint64_t));
}

DWORD FindListeningProcess(uint16_t port) {
    ULONG size = 65536;
    Array<uint64_t> buffer;
    ResizeBuffer(buffer, size);
    DWORD tableResult = GetExtendedTcpTable(buffer.Data(), &size, FALSE, AF_INET,
        TCP_TABLE_OWNER_PID_LISTENER, 0);
    for (int attempt = 0; tableResult == ERROR_INSUFFICIENT_BUFFER && attempt < maximumTableRetries; ++attempt) {
        ResizeBuffer(buffer, size);
        tableResult = GetExtendedTcpTable(buffer.Data(), &size, FALSE, AF_INET,
            TCP_TABLE_OWNER_PID_LISTENER, 0);
    }
    if (tableResult != NO_ERROR) {
        return 0;
    }
    const MIB_TCPTABLE_OWNER_PID* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buffer.Data());
    if (table == nullptr) {
        return 0;
    }
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const MIB_TCPROW_OWNER_PID& row = table->table[i];
        if (static_cast<u_short>(ntohs(static_cast<u_short>(row.dwLocalPort))) == port) {
            return row.dwOwningPid;
        }
    }
    return 0;
}

using QueryFunction = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

struct CommandLineHeader {
    USHORT length;
    USHORT maximumLength;
    wchar_t* text;
};

String ReadCommandLine(DWORD processId) {
    if (processId == 0) {
        return String();
    }
    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (processHandle == nullptr) {
        return String();
    }
    String commandLine;
    for (;;) {
        HMODULE module = GetModuleHandleW(L"ntdll.dll");
        if (module == nullptr) {
            break;
        }
        FARPROC queryAddress = GetProcAddress(module, "NtQueryInformationProcess");
        if (queryAddress == nullptr) {
            break;
        }
        QueryFunction queryFunction = reinterpret_cast<QueryFunction>(reinterpret_cast<void*>(queryAddress));
        Array<uint64_t> buffer;
        const ULONG bufferBytes = static_cast<ULONG>(commandLineBufferBytes);
        ResizeBuffer(buffer, bufferBytes);
        ULONG returnedLength = 0;
        const LONG queryResult = queryFunction(processHandle, processCommandLineInformation, buffer.Data(),
            bufferBytes, &returnedLength);
        if (queryResult < 0) {
            break;
        }
        const CommandLineHeader* header = reinterpret_cast<const CommandLineHeader*>(buffer.Data());
        if (header->text != nullptr) {
            const size_t textUnits = static_cast<size_t>(header->length) / sizeof(wchar_t);
            const size_t usableUnits = static_cast<size_t>(header->maximumLength) / sizeof(wchar_t);
            const size_t bufferUnits = static_cast<size_t>(commandLineBufferBytes) / sizeof(wchar_t);
            const size_t limitUnits = usableUnits > textUnits ? usableUnits : textUnits;
            if (textUnits > 0 && limitUnits <= bufferUnits) {
                commandLine = WideToUtf8(header->text, textUnits);
            }
        }
        break;
    }
    CloseHandle(processHandle);
    return commandLine;
}

}  // namespace

PortOwner FindPortOwner(uint16_t port) {
    PortOwner owner;
    const DWORD processId = FindListeningProcess(port);
    if (processId == 0) {
        return owner;
    }
    owner.found = true;
    owner.processId = static_cast<int64_t>(processId);
    const String commandLine = ReadCommandLine(processId);
    if (commandLine.IsEmpty()) {
        return owner;
    }
    int argumentCount = 0;
    WideString wideCommandLine(commandLine);
    LPWSTR* parsedArguments = CommandLineToArgvW(wideCommandLine.Data(), &argumentCount);
    if (parsedArguments == nullptr) {
        return owner;
    }
    for (int i = 0; i < argumentCount; ++i) {
        const wchar_t* item = parsedArguments[i];
        size_t itemLength = 0;
        while (item[itemLength] != L'\0') {
            ++itemLength;
        }
        owner.arguments.Push(WideToUtf8(item, itemLength));
    }
    LocalFree(parsedArguments);
    return owner;
}

}  // namespace HarmonyMcp
