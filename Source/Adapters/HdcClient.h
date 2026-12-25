#pragma once

#include "App/Configuration.h"
#include "Core/Array.h"
#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

struct HdcOutcome {
    bool succeeded = false;
    String output;                      // stdout without terminal line ending changes
    String problem;                     // text for the user, empty on success
};

struct DeviceEntry {
    String serial;                      // connect key, for example "127.0.0.1:5555"
    String transport;                   // "TCP", "USB", "UART"
    String state;                       // "Connected", "Offline", "Unauthorized", "Ready"
    String host;
};

Array<DeviceEntry> ParseDeviceList(const String& output);         // output of "hdc list targets -v"
bool IsValidSerial(const String& serial) noexcept;                 // 1..128 bytes, no '-' at the start, printable ASCII without space
String QuoteShellArgument(const String& text);                     // single quotes for the shell of the device
bool IsPlainAscii(const String& text) noexcept;                    // only bytes 0x20..0x7E
String EncodeShellCommand(const String& command);                  // keeps other characters alive on the way through hdc
String MakeUniqueName();                                           // "harmonyMcp-<process>-<ticks>-<number>"
HdcOutcome JudgeHdcOutput(const String& output, const String& errorOutput, uint32_t exitCode);

class HdcClient {
public:
    HdcClient(const Configuration& usedConfiguration, const Event* cancellationEvent) noexcept;   // both must outlive the client
    HdcOutcome Run(const Array<String>& arguments, uint32_t timeoutMilliseconds) const;
    HdcOutcome RunOn(const String& serial, const Array<String>& arguments, uint32_t timeoutMilliseconds) const;
    HdcOutcome Shell(const String& serial, const String& command, uint32_t timeoutMilliseconds) const;
    // Both work with every local path. The device path must have ASCII characters only. False without "FileTransfer finish".
    HdcOutcome SendPath(const String& serial, const String& localPath, const String& devicePath, uint32_t timeoutMilliseconds) const;
    HdcOutcome ReceivePath(const String& serial, const String& devicePath, const String& localPath, uint32_t timeoutMilliseconds) const;
    bool ListDevices(Array<DeviceEntry>& devices, String& problem) const;
    // requested may be empty: then exactly one connected device must exist.
    bool SelectDevice(const String& requested, String& serial, String& problem) const;
    const Event* Cancellation() const noexcept;                    // nullptr when the client cannot be cancelled
private:
    HdcOutcome RunIn(const String& workingDirectory, const Array<String>& arguments, uint32_t timeoutMilliseconds) const;
    const Configuration& configuration;
    const Event* cancellation;
};

}  // namespace HarmonyMcp
