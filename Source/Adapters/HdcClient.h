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
    bool timedOut = false;              // transport timeout, independent of command output
    bool started = false;               // the hdc command ran, even if later cancelled or timed out
    int64_t shellExitCode = -1;         // ShellWithStatus only. -1 when the shell did not emit our marker.
};

struct DeviceEntry {
    String serial;                      // connect key, for example "127.0.0.1:5555"
    String transport;                   // "TCP", "USB", "UART"
    String state;                       // "Connected", "Offline", "Unauthorized", "Ready"
    String host;
};

Array<DeviceEntry> ParseDeviceList(const String& output, bool* complete = nullptr);         // output of "hdc list targets -v"
bool IsValidSerial(const String& serial) noexcept;                 // 1..128 bytes, no '-' at the start, printable ASCII without space
String QuoteShellArgument(const String& text);                     // single quotes for the shell of the device
bool IsPlainAscii(const String& text) noexcept;                    // only bytes 0x20..0x7E
String EncodeShellCommand(const String& command);                  // keeps other characters alive on the way through hdc
String MakeUniqueName();                                           // "harmonyMcp-<process>-<ticks>-<number>"
HdcOutcome JudgeHdcOutput(const String& output, const String& errorOutput, uint32_t exitCode);

class HdcClient {
public:
    HdcClient(const Configuration& usedConfiguration, const Event* cancellationEvent, const LocalDeviceIdentity* target = nullptr) noexcept;   // both must outlive the client
    HdcOutcome Run(const Array<String>& arguments, uint32_t timeoutMilliseconds) const;
    HdcOutcome RunOn(const String& serial, const Array<String>& arguments, uint32_t timeoutMilliseconds) const;
    HdcOutcome Shell(const String& serial, const String& command, uint32_t timeoutMilliseconds) const;
    HdcOutcome ShellWithStatus(const String& serial, const String& command, uint32_t timeoutMilliseconds) const;
    // Both work with every local path. The device path must have ASCII characters only. False without "FileTransfer finish".
    HdcOutcome SendPath(const String& serial, const String& localPath, const String& devicePath, uint32_t timeoutMilliseconds,
                        const LocalDeviceIdentity* target = nullptr) const;
    HdcOutcome ReceivePath(const String& serial, const String& devicePath, const String& localPath, uint32_t timeoutMilliseconds,
                           bool overwrite = false) const;
    bool ListDevices(Array<DeviceEntry>& devices, String& problem, uint32_t timeoutMilliseconds = 15000) const;
    // requested may be empty: then exactly one connected device must exist.
    bool SelectDevice(const String& requested, String& serial, String& problem, uint32_t timeoutMilliseconds = 15000) const;
    bool SelectBoundDevice(const String& requested, String& serial, String& problem, uint32_t timeoutMilliseconds = 15000);
    bool VerifyTarget(String& problem) const { return !bound || identity.Verify(problem); }
    const Event* Cancellation() const noexcept;                    // nullptr when the client cannot be cancelled
    HdcClient ForCleanup() const noexcept;                           // independent of request cancellation, use with a short timeout
private:
    HdcOutcome RunIn(const String& workingDirectory, const Array<String>& arguments, uint32_t timeoutMilliseconds,
                     const String& exitMarker = String()) const;
    const Configuration& configuration;
    const Event* cancellation;
    LocalDeviceIdentity identity;
    bool bound = false;
};

}  // namespace HarmonyMcp
