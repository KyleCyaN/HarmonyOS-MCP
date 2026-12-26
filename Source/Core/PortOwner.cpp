#include "Core/PortOwner.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shellapi.h>
#include <string.h>

#include "Core/Path.h"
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
    DWORD selected = 0;
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const MIB_TCPROW_OWNER_PID& row = table->table[i];
        if (ntohs(static_cast<u_short>(row.dwLocalPort)) != port) {
            continue;
        }
        if (row.dwLocalAddr != INADDR_ANY && row.dwLocalAddr != htonl(INADDR_LOOPBACK)) {
            continue;
        }
        if (row.dwOwningPid == 0 || (selected != 0 && selected != row.dwOwningPid)) {
            return 0;
        }
        selected = row.dwOwningPid;
    }
    return selected;
}

using QueryFunction = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

struct CommandLineHeader {
    USHORT length;
    USHORT maximumLength;
    wchar_t* text;
};

String ReadCommandLine(DWORD processId, String& executable, uint64_t& created) {
    if (processId == 0) {
        return String();
    }
    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (processHandle == nullptr) {
        return String();
    }
    String commandLine;
    for (;;) {
        FILETIME startTime, exitTime, kernelTime, userTime;
        if (!GetProcessTimes(processHandle, &startTime, &exitTime, &kernelTime, &userTime)) {
            break;
        }
        created = (static_cast<uint64_t>(startTime.dwHighDateTime) << 32) | startTime.dwLowDateTime;
        wchar_t program[4096];
        DWORD length = 4096;
        if (!QueryFullProcessImageNameW(processHandle, 0, program, &length)) {
            break;
        }
        executable = WideToUtf8(program, length);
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

uint32_t LoopbackListenerPid(uint16_t port) {
    return FindListeningProcess(port);
}

PortOwner FindPortOwner(uint16_t port) {
    PortOwner owner;
    const DWORD processId = LoopbackListenerPid(port);
    if (processId == 0) {
        return owner;
    }
    owner.found = true;
    owner.processId = static_cast<int64_t>(processId);
    const String commandLine = ReadCommandLine(processId, owner.executable, owner.created);
    if (LoopbackListenerPid(port) != processId) {
        return PortOwner();
    }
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

bool LocalDeviceIdentity::Capture(const String& serial, String& problem, PortOwnerFunction lookup) {
    *this = LocalDeviceIdentity();
    const String prefix("127.0.0.1:");
    if (!serial.StartsWith(prefix)) {
        captured = true;
        return true;
    }
    int64_t value = 0;
    if (!serial.Substring(prefix.Length()).ParseInteger(value) || value < 1 || value > 65535 ||
        serial != prefix + String::FromInteger(value)) {
        problem = "Invalid local device port.";
        return false;
    }
    port = static_cast<uint16_t>(value);
    findOwner = lookup ? lookup : FindPortOwner;
    const PortOwner owner = findOwner(port);
    if (!owner.found || owner.processId <= 0 || (findOwner == FindPortOwner && !owner.created)) {
        problem = "Cannot verify the local device listener. Check the device connection.";
        return false;
    }
    pid = owner.processId;
    created = owner.created;
    captured = true;
    return true;
}

bool LocalDeviceIdentity::Verify(String& problem) const {
    if (!captured) {
        problem = "The local device identity was not captured.";
        return false;
    }
    if (!port) {
        return true;
    }
    const PortOwner owner = findOwner(port);
    if (!owner.found || owner.processId != pid || owner.created != created) {
        problem = "The local device listener changed. Select the device again.";
        return false;
    }
    return true;
}

// True when the program that listens on the port of the device is the emulator with this name.
bool IsDeviceOfEmulator(PortOwnerFunction findOwner, const String& serial, const String& emulatorName,
                        const String& executable, const String& instanceRoot, int64_t* observedPid) {
    const String prefix("127.0.0.1:");
    int64_t port = 0;
    if (!serial.StartsWith(prefix) || !serial.Substring(prefix.Length()).ParseInteger(port) || port < 1 || port > 65535 ||
        serial != prefix + String::FromInteger(port)) {
        return false;
    }
    const PortOwner owner = findOwner(static_cast<uint16_t>(port));
    if (!owner.found || owner.processId <= 0 || owner.arguments.IsEmpty() ||
        !FileNameOf(owner.arguments[0]).EqualsIgnoreCase("Emulator.exe")) {
        return false;
    }
    if (!executable.IsEmpty()) {
        const String expected = ResolveRealPath(executable);
        if (expected.IsEmpty() || !SamePath(expected, ResolveRealPath(owner.executable))) {
            return false;
        }
    }
    // Directory arguments such as -imageRoot can end with an unrelated instance name.
    bool started = false;
    bool hasPort = false;
    bool hasRoot = false;
    for (size_t i = 1; i < owner.arguments.Count(); ++i) {
        const String& argument = owner.arguments[i];
        if (argument.EqualsIgnoreCase("-start")) {
            if (started || ++i == owner.arguments.Count() || owner.arguments[i] != emulatorName) {
                return false;
            }
            started = true;
        } else if (argument.EqualsIgnoreCase("-hdcport")) {
            int64_t configuredPort = 0;
            if (hasPort || ++i == owner.arguments.Count() || !owner.arguments[i].ParseInteger(configuredPort) || configuredPort != port) {
                return false;
            }
            hasPort = true;
        } else if (argument.EqualsIgnoreCase("-instancePath")) {
            if (hasRoot || ++i == owner.arguments.Count()) {
                return false;
            }
            hasRoot = true;
            if (!instanceRoot.IsEmpty()) {
                const String expected = ResolveRealPath(instanceRoot);
                if (expected.IsEmpty() || !SamePath(expected, ResolveRealPath(owner.arguments[i]))) {
                    return false;
                }
            }
        }
    }
    if (!started || (!instanceRoot.IsEmpty() && !hasRoot)) {
        return false;
    }
    if (observedPid != nullptr) {
        *observedPid = owner.processId;
    }
    return true;
}

}  // namespace HarmonyMcp
