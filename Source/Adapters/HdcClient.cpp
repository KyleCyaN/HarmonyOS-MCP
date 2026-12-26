#include "Adapters/HdcClient.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/WideString.h"

#include <process.h>
#include <string.h>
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

// Pin each directory while visiting it. Do not descend through reparse points or redirected parents.
HANDLE PinDirectory(const String& path) {
    const WideString native(ExtendedPath(path));
    const HANDLE handle = CreateFileW(native.Data(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return INVALID_HANDLE_VALUE;
    }
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY ||
        !SamePath(ResolveRealPath(path), path)) {
        CloseHandle(handle);
        return INVALID_HANDLE_VALUE;
    }
    return handle;
}

// CopyFileW preserves the read-only bit. Only change attributes on a plain,
// unshared copy inside a pinned staging directory, never on a link or the original.
bool RemoveStagedFile(const String& path) {
    uint32_t error = 0;
    if (RemoveFile(path, error)) {
        return true;
    }
    if (error != ERROR_ACCESS_DENIED || !SamePath(ResolveRealPath(path), path)) {
        return false;
    }
    const WideString native(ExtendedPath(path));
    const HANDLE file = CreateFileW(native.Data(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, 0,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info = {};
    FILE_BASIC_INFO attributes = {};
    attributes.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    const bool changed = GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY)) == FILE_ATTRIBUTE_READONLY &&
        SetFileInformationByHandle(file, FileBasicInfo, &attributes, sizeof(attributes));
    CloseHandle(file);
    return changed && RemoveFile(path, error);
}

// Only called inside a freshly reserved receive directory, never on the user's target.
bool ClearStagingDirectory(const String& directory, unsigned depth) {
    Array<DirectoryEntry> entries;
    uint32_t error = 0;
    if (depth > 128 || !ListDirectory(directory, entries, error)) {
        return false;
    }
    bool cleared = true;
    for (const DirectoryEntry& entry : entries) {
        const String path = JoinPath(directory, entry.name);
        if (entry.name.IsEmpty() || NormalizePath(path) != path) {
            cleared = false;
            continue;
        }
        if (!entry.isDirectory) {
            cleared = RemoveStagedFile(path) && cleared;
            continue;
        }
        if (!entry.isLink) {
            const HANDLE child = PinDirectory(path);
            if (child == INVALID_HANDLE_VALUE) {
                cleared = false;
                continue;
            }
            cleared = ClearStagingDirectory(path, depth + 1) && cleared;
            CloseHandle(child);
        }
        cleared = RemoveEmptyDirectory(path, error) && cleared;
    }
    return cleared;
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

Array<DeviceEntry> ParseDeviceList(const String& output, bool* complete) {
    Array<DeviceEntry> devices;
    bool emptyMarker = false;
    if (complete) {
        *complete = false;
    }
    const Array<String> lines = output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (line.IsEmpty()) {
            continue;
        }
        if (line == "[Empty]") {
            emptyMarker = true;
            continue;
        }
        const Array<String> rawParts = lines[i].Split('\t');
        if (rawParts.IsEmpty() || !IsValidSerial(rawParts[0].Trim())) {
            return {};
        }
        // HDC may pad the serial with extra tabs. Do not shift host data into a missing state.
        size_t transport = 1;
        while (transport < rawParts.Count() && rawParts[transport].Trim().IsEmpty()) {
            ++transport;
        }
        if (transport + 1 >= rawParts.Count()) {
            return {};
        }
        DeviceEntry entry;
        entry.serial = rawParts[0].Trim();
        entry.transport = rawParts[transport].Trim();
        entry.state = rawParts[transport + 1].Trim();
        if (entry.state.IsEmpty() || entry.transport == "Connected") {
            return {};
        }
        for (size_t j = transport + 2; j < rawParts.Count() && entry.host.IsEmpty(); ++j) {
            entry.host = rawParts[j].Trim();
        }
        devices.Push(entry);
    }
    if (emptyMarker && !devices.IsEmpty()) {
        return {};
    }
    if (complete) {
        *complete = true;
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

HdcClient::HdcClient(const Configuration& usedConfiguration, const Event* cancellationEvent, const LocalDeviceIdentity* target) noexcept
    : configuration(usedConfiguration), cancellation(cancellationEvent) {
    if (target) {
        identity = *target;
        bound = true;
    }
}

bool HdcClient::SelectBoundDevice(const String& requested, String& serial, String& problem, uint32_t timeout) {
    if (!SelectDevice(requested, serial, problem, timeout)) {
        return false;
    }
    bound = identity.Capture(serial, problem, configuration.deviceOwner);
    return bound;
}

const Event* HdcClient::Cancellation() const noexcept {
    return cancellation;
}

HdcClient HdcClient::ForCleanup() const noexcept {
    return HdcClient(configuration, nullptr, bound ? &identity : nullptr);
}

HdcOutcome HdcClient::Run(const Array<String>& arguments, uint32_t timeoutMilliseconds) const {
    return RunIn(String(), arguments, timeoutMilliseconds);
}

HdcOutcome HdcClient::RunIn(const String& workingDirectory, const Array<String>& arguments, uint32_t timeoutMilliseconds,
                            const String& exitMarker) const {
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
    if (bound && !identity.Verify(outcome.problem)) {
        return outcome;
    }
    const ProcessResult result = RunProcess(request);
    if (bound && !identity.Verify(outcome.problem)) {
        outcome.started = result.started;
        return outcome;
    }
    switch (result.status) {
        case ProcessStatus::StartFailed:
            outcome.problem = String("hdc could not be started: ") + DescribeSystemError(result.systemError);
            break;
        case ProcessStatus::TimedOut:
            outcome.timedOut = true;
            if (timeoutMilliseconds % 1000 != 0) {
                outcome.problem = String::Format("hdc did not answer within %u ms.", static_cast<unsigned int>(timeoutMilliseconds));
            } else {
                outcome.problem = String::Format("hdc did not answer within %u %s.", static_cast<unsigned int>(timeoutMilliseconds / 1000),
                                                timeoutMilliseconds == 1000 ? "second" : "seconds");
            }
            outcome.output = result.output;
            break;
        case ProcessStatus::Cancelled:
            outcome.problem = String("The operation was cancelled.");
            outcome.output = result.output;
            break;
        case ProcessStatus::Completed:
            if (result.outputTruncated) {
                outcome.problem = "hdc output was truncated. Reduce the requested data and retry.";
                break;
            }
            if (!exitMarker.IsEmpty()) {
                // A verified suffix belongs to this shell command. Its stdout may legitimately start with [Fail].
                // Process failures and hdc diagnostics on stderr still take precedence.
                const size_t marker = result.output.IndexOf(exitMarker);
                int64_t status = -1;
                if (marker != String::notFound && result.output.Substring(marker + exitMarker.Length()).Trim().ParseInteger(status)
                    && status >= 0 && status <= 255) {
                    outcome = JudgeHdcOutput(String(), result.errorOutput, result.exitCode);
                    if (outcome.succeeded) {
                        outcome.output = result.output.Substring(0, marker);
                        outcome.shellExitCode = status;
                    }
                    break;
                }
            }
            outcome = JudgeHdcOutput(result.output, result.errorOutput, result.exitCode);
            break;
    }
    outcome.started = result.started;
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

HdcOutcome HdcClient::ShellWithStatus(const String& serial, const String& command, uint32_t timeoutMilliseconds) const {
    if (!IsValidSerial(serial)) {
        return InvalidSerialOutcome(serial);
    }
    const String marker = String("harmonyMcpExit-") + MakeUniqueName() + "=";
    Array<String> arguments;
    arguments.Push("-t");
    arguments.Push(serial);
    arguments.Push("shell");
    arguments.Push(EncodeShellCommand(command + "\necho " + marker + "$?"));
    return RunIn(String(), arguments, timeoutMilliseconds, marker);
}

namespace {

// A Unicode basename needs an ASCII staging copy. Compare it with the
// original through read handles and keep the copy locked through file send.
HANDLE VerifiedCopy(const WideString& source, const WideString& target, const Event* stop) {
    const DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN;
    HANDLE staged = CreateFileW(target.Data(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, flags, nullptr);
    if (staged == INVALID_HANDLE_VALUE) {
        return staged;
    }
    HANDLE original = CreateFileW(source.Data(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, flags, nullptr);
    BY_HANDLE_FILE_INFORMATION info = {};
    bool same = original != INVALID_HANDLE_VALUE && GetFileInformationByHandle(staged, &info) && info.nNumberOfLinks == 1 &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
    char left[16384];
    char right[16384];
    while (same) {
        DWORD a = 0;
        DWORD b = 0;
        same = (!stop || !stop->IsSignaled()) && ReadFile(original, left, sizeof(left), &a, nullptr) &&
            ReadFile(staged, right, sizeof(right), &b, nullptr) && a == b && !memcmp(left, right, a);
        if (!a) {
            break;
        }
    }
    if (original != INVALID_HANDLE_VALUE) {
        CloseHandle(original);
    }
    if (!same) {
        CloseHandle(staged);
        return INVALID_HANDLE_VALUE;
    }
    return staged;
}

}  // namespace

HdcOutcome HdcClient::SendPath(const String& serial, const String& localPath, const String& devicePath, uint32_t timeoutMilliseconds,
                               const LocalDeviceIdentity* targetIdentity) const {
    if (targetIdentity) {
        return HdcClient(configuration, cancellation, targetIdentity).SendPath(serial, localPath, devicePath, timeoutMilliseconds);
    }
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
    String transferDirectory;
    String problem;
    if (!configuration.PrepareCacheDirectory("transfer", transferDirectory, problem)) {
        return ProblemOutcome(problem);
    }
    const HANDLE pinned = PinDirectory(transferDirectory);
    if (pinned == INVALID_HANDLE_VALUE) {
        return ProblemOutcome(String("Could not verify the transfer directory: ") + transferDirectory);
    }
    const String temporaryName = MakeUniqueName();
    const String temporaryPath = JoinPath(transferDirectory, temporaryName);
    const WideString source(ExtendedPath(localPath));
    const WideString target(ExtendedPath(temporaryPath));
    if (!CopyFileW(source.Data(), target.Data(), TRUE)) {
        const DWORD copyError = GetLastError();
        CloseHandle(pinned);
        return ProblemOutcome(String("The local file could not be copied: ") + DescribeSystemError(copyError));
    }
    const HANDLE staged = VerifiedCopy(source, target, cancellation);
    HdcOutcome outcome;
    if (staged == INVALID_HANDLE_VALUE) {
        outcome.problem = "Cannot verify the temporary file for transfer.";
    } else {
        outcome = CheckTransfer(RunIn(transferDirectory, TransferArguments(serial, "send", temporaryName, devicePath), timeoutMilliseconds));
        CloseHandle(staged);
    }
    if (!RemoveStagedFile(temporaryPath)) {
        outcome.problem.Append(outcome.succeeded ? "Transfer succeeded. " : " ");
        outcome.problem.Append(String("Could not clean up the temporary file: ") + temporaryPath);
        outcome.succeeded = false;
    }
    CloseHandle(pinned);
    return outcome;
}

HdcOutcome HdcClient::ReceivePath(const String& serial, const String& devicePath, const String& localPath, uint32_t timeoutMilliseconds,
                                  bool overwrite) const {
    if (!IsValidSerial(serial)) {
        return InvalidSerialOutcome(serial);
    }
    if (!IsPlainAscii(devicePath)) {
        return ProblemOutcome(String(devicePathProblem) + devicePath);
    }
    if (DirectoryExists(localPath)) {
        return ProblemOutcome(String("An existing directory cannot be replaced: ") + localPath);
    }
    // A destination equal to a missing configured root has no authorized sibling.
    // Verify the parent before creating any directories or receiving any content.
    const String parent = ParentOf(localPath);
    String checkedParent;
    String problem;
    if (!configuration.CheckWritePath(parent, checkedParent, problem)) {
        return ProblemOutcome(problem);
    }
    if (!SamePath(checkedParent, parent)) {
        return ProblemOutcome("The transfer directory was redirected.");
    }
    uint32_t systemError = 0;
    if (!CreateDirectories(parent, systemError)) {
        return ProblemOutcome(String("The local directory could not be created: ") + DescribeSystemError(systemError));
    }
    // Reserve a new staging directory beside the destination. Never clean up a name that was already taken.
    const String staging = JoinPath(parent, MakeUniqueName());
    const WideString native(ExtendedPath(staging));
    if (!SamePath(ResolveRealPath(parent), parent) || !CreateDirectoryW(native.Data(), nullptr)) {
        return ProblemOutcome(String("Could not reserve a new transfer directory in ") + parent);
    }
    const HANDLE pinned = PinDirectory(staging);
    if (pinned == INVALID_HANDLE_VALUE) {
        return ProblemOutcome(String("Could not verify the transfer directory: ") + staging);
    }
    const String temporaryName("harmonyMcp-data");
    const String temporaryPath = JoinPath(staging, temporaryName);
    HdcOutcome outcome = CheckTransfer(RunIn(staging, TransferArguments(serial, "recv", devicePath, temporaryName), timeoutMilliseconds));
    if (outcome.succeeded) {
        if (cancellation != nullptr && cancellation->IsSignaled()) {
            outcome.problem = "The operation was cancelled.";
        } else if (!SamePath(ResolveRealPath(temporaryPath), temporaryPath) || !SamePath(ResolveRealPath(localPath), localPath)) {
            outcome.problem = "The source or destination was redirected during transfer.";
        } else if (!MovePath(temporaryPath, localPath, systemError, overwrite && FileExists(temporaryPath))) {
            outcome.problem = String("The received file could not be renamed: ") + DescribeSystemError(systemError);
        }
        outcome.succeeded = outcome.problem.IsEmpty();
    }
    const bool cleared = outcome.succeeded || ClearStagingDirectory(staging, 0);
    CloseHandle(pinned);
    if (!RemoveEmptyDirectory(staging, systemError) || !cleared) {
        const String warning = String(" Could not fully clean up the transfer directory: ") + staging;
        if (outcome.succeeded) {
            outcome.output.Append(warning);
        } else {
            outcome.problem.Append(warning);
        }
    }
    return outcome;
}

bool HdcClient::ListDevices(Array<DeviceEntry>& devices, String& problem, uint32_t timeoutMilliseconds) const {
    devices.Clear();
    problem.Clear();
    Array<String> arguments;
    arguments.Push(String("list"));
    arguments.Push(String("targets"));
    arguments.Push(String("-v"));
    const HdcOutcome outcome = Run(arguments, timeoutMilliseconds);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    bool complete = false;
    devices = ParseDeviceList(outcome.output, &complete);
    if (!complete) {
        problem = "The device list is incomplete or inconsistent. Retry device_list.";
    }
    return complete;
}

bool HdcClient::SelectDevice(const String& requested, String& serial, String& problem, uint32_t timeoutMilliseconds) const {
    serial.Clear();
    problem.Clear();
    if (!requested.IsEmpty() && !IsValidSerial(requested)) {
        problem = InvalidSerialOutcome(requested).problem;
        return false;
    }
    Array<DeviceEntry> devices;
    if (!ListDevices(devices, problem, timeoutMilliseconds)) {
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
            for (size_t j = i + 1; j < devices.Count(); ++j) {
                if (devices[j].serial == requested) {
                    problem = "The device list contains duplicate serials. Retry device_list.";
                    return false;
                }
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
    for (const auto& device : devices) {
        if (device.serial == connected[0].serial && device.state != "Connected") {
            problem = "The device list contains conflicting states. Retry device_list.";
            return false;
        }
    }
    serial = connected[0].serial;
    return true;
}

}  // namespace HarmonyMcp
