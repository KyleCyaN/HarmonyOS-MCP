#include "Adapters/HdcClient.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"

#include <process.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const devicePathProblem = "hdc can only use device paths with ASCII characters: ";

HdcOutcome InvalidSerialOutcome(const String& serial) {
    HdcOutcome outcome;
    outcome.problem = String("The device serial is not valid: ") + serial;
    return outcome;
}

bool IsPlainName(const String& name) noexcept {
    if (name.IsEmpty() || !IsPlainAscii(name)) {
        return false;
    }
    return name[0] != '-';
}

HdcOutcome ProblemOutcome(const String& problem) {
    HdcOutcome outcome;
    outcome.problem = problem;
    return outcome;
}

HdcOutcome CheckTransfer(const HdcOutcome& outcome) {
    if (!outcome.succeeded) {
        return outcome;
    }
    if (!outcome.output.Contains(String("FileTransfer finish"))) {
        HdcOutcome unconfirmed = outcome;
        unconfirmed.succeeded = false;
        unconfirmed.problem = String("hdc did not confirm the transfer: ") + outcome.output.Trim();
        return unconfirmed;
    }
    return outcome;
}

Array<String> TransferArguments(const String& serial, const char* direction, const String& source, const String& target) {
    Array<String> arguments;
    arguments.Push(String("-t"));
    arguments.Push(serial);
    arguments.Push(String("file"));
    arguments.Push(String(direction));
    arguments.Push(source);
    arguments.Push(target);
    return arguments;
}

}  // namespace

Array<DeviceEntry> ParseDeviceList(const String& output) {
    Array<DeviceEntry> devices;
    const Array<String> lines = output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (line.IsEmpty() || line == String("[Empty]")) {
            continue;
        }
        const Array<String> rawParts = line.Split('\t');
        Array<String> parts;
        for (size_t j = 0; j < rawParts.Count(); ++j) {
            const String part = rawParts[j].Trim();
            if (!part.IsEmpty()) {
                parts.Push(part);
            }
        }
        if (parts.Count() < 3) {
            continue;
        }
        DeviceEntry entry;
        entry.serial = parts[0];
        entry.transport = parts[1];
        entry.state = parts[2];
        if (parts.Count() > 3) {
            entry.host = parts[3];
        }
        devices.Push(entry);
    }
    return devices;
}

bool IsValidSerial(const String& serial) noexcept {
    const size_t length = serial.Length();
    if (length == 0 || length > 128) {
        return false;
    }
    if (serial[0] == '-') {
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        const unsigned char character = static_cast<unsigned char>(serial[i]);
        if (character <= 0x20 || character >= 0x7F) {
            return false;
        }
    }
    return true;
}

String QuoteShellArgument(const String& text) {
    String result("'");
    result.Append(text.Replace(String("'"), String("'\\''")));
    result.Append("'");
    return result;
}

bool IsPlainAscii(const String& text) noexcept {
    const size_t length = text.Length();
    for (size_t i = 0; i < length; ++i) {
        const unsigned char character = static_cast<unsigned char>(text[i]);
        if (character < 0x20 || character > 0x7E) {
            return false;
        }
    }
    return true;
}

String EncodeShellCommand(const String& command) {
    const size_t length = command.Length();
    bool needsEncoding = false;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char character = static_cast<unsigned char>(command[i]);
        if ((character < 0x20 && character != '\n' && character != '\t') || character > 0x7E) {
            needsEncoding = true;
            break;
        }
    }
    if (!needsEncoding) {
        return command;
    }
    // hdc turns every non-ASCII byte into '?'; printf on the device restores the bytes.
    String result("eval \"$(printf '");
    for (size_t i = 0; i < length; ++i) {
        const unsigned char character = static_cast<unsigned char>(command[i]);
        if (character < 0x20 || character > 0x7E || character == '\\' || character == '\'' || character == '%') {
            result.Append(String::Format("\\%03o", static_cast<unsigned int>(character)));
        } else {
            result.AppendCharacter(static_cast<char>(character));
        }
    }
    result.Append("')\"");
    return result;
}

String MakeUniqueName() {
    static volatile long nameCounter = 0;
    const long number = InterlockedIncrement(&nameCounter);
    return String::Format("harmonyMcp-%d-%llu-%ld", _getpid(),
                          static_cast<unsigned long long>(GetTickCount64()), number);
}

HdcOutcome JudgeHdcOutput(const String& output, const String& errorOutput, uint32_t exitCode) {
    const String trimmed = output.Trim();
    const String trimmedError = errorOutput.Trim();
    HdcOutcome outcome;
    outcome.output = output;
    bool failed = false;
    String failureText;
    if (trimmed.StartsWith(String("[Fail]"))) {
        failed = true;
        failureText = trimmed.Substring(6).Trim();
    } else if (trimmedError.StartsWith(String("[Fail]"))) {
        failed = true;
        failureText = trimmedError.Substring(6).Trim();
    } else if (exitCode != 0) {
        failed = true;
        failureText = trimmedError;
        if (failureText.IsEmpty()) {
            failureText = trimmed;
        }
        if (failureText.IsEmpty()) {
            failureText = String::Format("exit code %u", static_cast<unsigned int>(exitCode));
        }
    }
    if (failed) {
        outcome.problem = String("hdc: ") + failureText;
        return outcome;
    }
    outcome.succeeded = true;
    return outcome;
}

HdcClient::HdcClient(const Configuration& usedConfiguration, const Event* cancellationEvent) noexcept
    : configuration(usedConfiguration), cancellation(cancellationEvent) {
}

const Event* HdcClient::Cancellation() const noexcept {
    return cancellation;
}

HdcOutcome HdcClient::Run(const Array<String>& arguments, uint32_t timeoutMilliseconds) const {
    return RunIn(String(), arguments, timeoutMilliseconds);
}

HdcOutcome HdcClient::RunIn(const String& workingDirectory, const Array<String>& arguments, uint32_t timeoutMilliseconds) const {
    HdcOutcome outcome;
    if (configuration.devecoHome.IsEmpty() || !FileExists(configuration.HdcPath())) {
        outcome.problem = String("hdc was not found. Run env_doctor for details.");
        return outcome;
    }
    ProcessRequest request;
    request.program = configuration.HdcPath();
    request.arguments = arguments;
    request.workingDirectory = workingDirectory;
    request.timeoutMilliseconds = timeoutMilliseconds;
    request.keepChildrenAlive = true;
    if (cancellation != nullptr) {
        request.cancelEvent = cancellation->Handle();
    }
    const ProcessResult result = RunProcess(request);
    switch (result.status) {
        case ProcessStatus::StartFailed:
            outcome.problem = String("hdc could not be started: ") + DescribeSystemError(result.systemError);
            break;
        case ProcessStatus::TimedOut:
            outcome.problem = String::Format("hdc did not answer within %u seconds.", static_cast<unsigned int>(timeoutMilliseconds / 1000));
            outcome.output = result.output;
            break;
        case ProcessStatus::Cancelled:
            outcome.problem = String("The operation was cancelled.");
            outcome.output = result.output;
            break;
        case ProcessStatus::Completed:
            outcome = JudgeHdcOutput(result.output, result.errorOutput, result.exitCode);
            break;
    }
    return outcome;
}

HdcOutcome HdcClient::RunOn(const String& serial, const Array<String>& arguments, uint32_t timeoutMilliseconds) const {
    if (!IsValidSerial(serial)) {
        return InvalidSerialOutcome(serial);
    }
    Array<String> fullArguments;
    fullArguments.Push(String("-t"));
    fullArguments.Push(serial);
    for (size_t i = 0; i < arguments.Count(); ++i) {
        fullArguments.Push(arguments[i]);
    }
    return Run(fullArguments, timeoutMilliseconds);
}

HdcOutcome HdcClient::Shell(const String& serial, const String& command, uint32_t timeoutMilliseconds) const {
    Array<String> arguments;
    arguments.Push(String("shell"));
    arguments.Push(EncodeShellCommand(command));
    return RunOn(serial, arguments, timeoutMilliseconds);
}

HdcOutcome HdcClient::SendPath(const String& serial, const String& localPath, const String& devicePath, uint32_t timeoutMilliseconds) const {
    if (!IsValidSerial(serial)) {
        return InvalidSerialOutcome(serial);
    }
    if (!IsPlainAscii(devicePath)) {
        return ProblemOutcome(String(devicePathProblem) + devicePath);
    }
    if (IsPlainAscii(localPath)) {
        return CheckTransfer(RunIn(String(), TransferArguments(serial, "send", localPath, devicePath), timeoutMilliseconds));
    }
    const String fileName = FileNameOf(localPath);
    if (IsPlainName(fileName)) {
        return CheckTransfer(RunIn(ParentOf(localPath), TransferArguments(serial, "send", fileName, devicePath), timeoutMilliseconds));
    }
    if (DirectoryExists(localPath)) {
        return CheckTransfer(RunIn(localPath, TransferArguments(serial, "send", String("."), devicePath), timeoutMilliseconds));
    }
    if (configuration.cacheRoot.IsEmpty()) {
        return ProblemOutcome(String("The name of the local file has characters that hdc cannot read. Rename the file or set cacheRoot in the configuration file."));
    }
    const HdcOutcome probe = Shell(serial,
                                   String("[ -d ") + QuoteShellArgument(devicePath) + " ] && echo harmonyMcpDirectory",
                                   15000);
    if (!probe.succeeded) {
        return probe;
    }
    if (probe.output.Contains(String("harmonyMcpDirectory")) || devicePath.EndsWith(String("/"))) {
        return ProblemOutcome(String("The device path is a directory. Name the new file, with ASCII characters only: ") + devicePath);
    }
    const String transferDirectory = JoinPath(configuration.cacheRoot, String("transfer"));
    uint32_t systemError = 0;
    if (!CreateDirectories(transferDirectory, systemError)) {
        return ProblemOutcome(String("The transfer directory could not be created: ") + DescribeSystemError(systemError));
    }
    const String temporaryName = MakeUniqueName();
    const String temporaryPath = JoinPath(transferDirectory, temporaryName);
    if (!CopyWholeFile(localPath, temporaryPath, systemError)) {
        return ProblemOutcome(String("The local file could not be copied: ") + DescribeSystemError(systemError));
    }
    const HdcOutcome outcome = RunIn(transferDirectory, TransferArguments(serial, "send", temporaryName, devicePath), timeoutMilliseconds);
    uint32_t removalError = 0;
    (void)RemoveFile(temporaryPath, removalError);
    return CheckTransfer(outcome);
}

HdcOutcome HdcClient::ReceivePath(const String& serial, const String& devicePath, const String& localPath, uint32_t timeoutMilliseconds) const {
    if (!IsValidSerial(serial)) {
        return InvalidSerialOutcome(serial);
    }
    if (!IsPlainAscii(devicePath)) {
        return ProblemOutcome(String(devicePathProblem) + devicePath);
    }
    if (IsPlainAscii(localPath)) {
        return CheckTransfer(RunIn(String(), TransferArguments(serial, "recv", devicePath, localPath), timeoutMilliseconds));
    }
    const String fileName = FileNameOf(localPath);
    if (IsPlainName(fileName)) {
        return CheckTransfer(RunIn(ParentOf(localPath), TransferArguments(serial, "recv", devicePath, fileName), timeoutMilliseconds));
    }
    const String parent = ParentOf(localPath);
    const String temporaryName = MakeUniqueName();
    const String temporaryPath = JoinPath(parent, temporaryName);
    const HdcOutcome outcome = CheckTransfer(RunIn(parent, TransferArguments(serial, "recv", devicePath, temporaryName), timeoutMilliseconds));
    uint32_t systemError = 0;
    if (!outcome.succeeded) {
        (void)RemoveFile(temporaryPath, systemError);
        return outcome;
    }
    if (!MovePath(temporaryPath, localPath, systemError)) {
        uint32_t ignoredError = 0;
        (void)RemoveFile(temporaryPath, ignoredError);
        return ProblemOutcome(String("The received file could not be renamed: ") + DescribeSystemError(systemError));
    }
    return outcome;
}

bool HdcClient::ListDevices(Array<DeviceEntry>& devices, String& problem) const {
    devices.Clear();
    problem.Clear();
    Array<String> arguments;
    arguments.Push(String("list"));
    arguments.Push(String("targets"));
    arguments.Push(String("-v"));
    const HdcOutcome outcome = Run(arguments, 15000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    devices = ParseDeviceList(outcome.output);
    return true;
}

bool HdcClient::SelectDevice(const String& requested, String& serial, String& problem) const {
    serial.Clear();
    problem.Clear();
    if (!requested.IsEmpty() && !IsValidSerial(requested)) {
        problem = InvalidSerialOutcome(requested).problem;
        return false;
    }
    Array<DeviceEntry> devices;
    if (!ListDevices(devices, problem)) {
        return false;
    }
    if (!requested.IsEmpty()) {
        for (size_t i = 0; i < devices.Count(); ++i) {
            if (devices[i].serial != requested) {
                continue;
            }
            if (devices[i].state != String("Connected")) {
                problem = String("Device ") + requested + String(" is not ready; its state is ") + devices[i].state + String(".");
                return false;
            }
            serial = requested;
            return true;
        }
        problem = String("Device ") + requested + String(" was not found. Use device_list to see all devices.");
        return false;
    }
    Array<DeviceEntry> connected;
    for (size_t i = 0; i < devices.Count(); ++i) {
        if (devices[i].state == String("Connected")) {
            connected.Push(devices[i]);
        }
    }
    if (connected.IsEmpty()) {
        problem = String("No device is connected. Start an emulator with emulator_start or connect a device with device_connect.");
        return false;
    }
    if (connected.Count() > 1) {
        String serials;
        for (size_t i = 0; i < connected.Count(); ++i) {
            if (i > 0) {
                serials.Append(", ");
            }
            serials.Append(connected[i].serial);
        }
        problem = String("Several devices are connected; choose one with the parameter device: ") + serials;
        return false;
    }
    serial = connected[0].serial;
    return true;
}

}  // namespace HarmonyMcp
