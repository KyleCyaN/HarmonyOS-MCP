#include "Adapters/EmulatorClient.h"

#include "Core/FileSystem.h"
#include "Core/Process.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const missingProgramProblem = "The emulator program was not found. Run env_doctor for details.";
const char* const invalidNameProblem =
    "The emulator name is not valid. Use 1 to 64 letters, digits, spaces, dots, hyphens or underscores.";

String TextOfValue(const JsonValue& value) {
    if (value.IsText()) {
        return value.AsText();
    }
    if (value.Kind() == JsonKind::Boolean) {
        return value.AsBoolean() ? String("true") : String("false");
    }
    if (value.IsInteger()) {
        return String::FromInteger(value.AsInteger());
    }
    return String();
}

String LookUp(const JsonValue& object, const char* name) {
    const String key(name);
    if (const JsonValue* direct = object.Find(key)) {
        return TextOfValue(*direct);
    }
    const size_t dotIndex = key.IndexOf(String("."));
    if (dotIndex == String::notFound) {
        return String();
    }
    const Array<String> parts = key.Split('.');
    const JsonValue* current = &object;
    for (size_t i = 0; i < parts.Count(); ++i) {
        current = current->Find(parts[i]);
        if (current == nullptr) {
            return String();
        }
    }
    return TextOfValue(*current);
}

bool NextPause(const Event* cancellation, uint32_t milliseconds) {
    if (cancellation == nullptr) {
        Event pause;
        (void)pause.Wait(milliseconds);
        return true;
    }
    return !cancellation->Wait(milliseconds);
}

bool IsPlainNameByte(unsigned char sharedByte) {
    if ((sharedByte >= 'a' && sharedByte <= 'z') || (sharedByte >= 'A' && sharedByte <= 'Z') ||
        (sharedByte >= '0' && sharedByte <= '9')) {
        return true;
    }
    if (sharedByte == ' ' || sharedByte == '.' || sharedByte == '-' || sharedByte == '_') {
        return true;
    }
    return sharedByte >= 0x80;
}

String FirstTextOf(const String& first, const String& second) {
    return first.IsEmpty() ? second : first;
}

bool IsValidNewName(const String& name) {
    for (size_t i = 0; i < name.Length(); ++i) {
        const unsigned char character = static_cast<unsigned char>(name[i]);
        if (character >= 0x80 || character == '.' || character == '-') {
            return false;
        }
    }
    return true;
}

}  // namespace

bool IsValidEmulatorName(const String& name) noexcept {
    const size_t count = name.Length();
    if (count == 0 || count > 64) {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(name[0]);
    if (first == '-' || first == ' ') {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!IsPlainNameByte(static_cast<unsigned char>(name[i]))) {
            return false;
        }
    }
    return true;
}

bool ParseEmulatorInstances(const String& output, Array<EmulatorInstance>& instances) {
    instances.Clear();
    const String trimmed = output.Trim();
    if (trimmed.IsEmpty() || trimmed == String("[Empty]")) {
        return true;
    }
    const char first = trimmed[0];
    if (first != '[' && first != '{') {
        const Array<String> lines = output.SplitLines();
        for (size_t i = 0; i < lines.Count(); ++i) {
            const String line = lines[i].Trim();
            if (line.IsEmpty()) {
                continue;
            }
            EmulatorInstance instance;
            instance.name = line;
            instances.Push(instance);
        }
        return true;
    }

    JsonValue parsed;
    JsonParseError error;
    if (!ParseJson(trimmed, parsed, error)) {
        return false;
    }
    Array<JsonValue> items;
    if (parsed.IsObject()) {
        items.Push(parsed);
    } else if (parsed.IsArray()) {
        for (size_t i = 0; i < parsed.Count(); ++i) {
            items.Push(parsed.ItemAt(i));
        }
    } else {
        return false;
    }

    for (size_t i = 0; i < items.Count(); ++i) {
        const JsonValue& item = items[i];
        if (!item.IsObject()) {
            return false;
        }
        EmulatorInstance instance;
        instance.name = LookUp(item, "name");
        if (instance.name.IsEmpty()) {
            continue;
        }
        instance.deviceType = LookUp(item, "deviceType");
        instance.deviceModel = LookUp(item, "deviceModel");
        instance.osVersion = FirstTextOf(LookUp(item, "os.osVersion"), LookUp(item, "osVersion"));
        instance.instancePath = LookUp(item, "instancePath");
        int64_t port = 0;
        const String portText = LookUp(item, "hw.hdc.port");
        if (portText.ParseInteger(port)) {
            instance.hdcPort = port;
        }
        const String running = LookUp(item, "isRunning");
        if (running.EqualsIgnoreCase("true") || running.EqualsIgnoreCase("false")) {
            instance.runningKnown = true;
            instance.running = running.EqualsIgnoreCase(String("true"));
        }
        instances.Push(instance);
    }
    return true;
}

bool ParseEmulatorImages(const String& output, Array<EmulatorImage>& images) {
    images.Clear();
    const String trimmed = output.Trim();
    if (trimmed.IsEmpty() || trimmed == String("[Empty]")) {
        return true;
    }
    JsonValue parsed;
    JsonParseError error;
    if (!ParseJson(trimmed, parsed, error)) {
        return false;
    }
    if (!parsed.IsArray()) {
        return false;
    }
    for (size_t i = 0; i < parsed.Count(); ++i) {
        const JsonValue& item = parsed.ItemAt(i);
        if (!item.IsObject()) {
            return false;
        }
        EmulatorImage image;
        image.softwareVersion = LookUp(item, "SoftWareVersion");
        image.deviceType = LookUp(item, "deviceType");
        image.osVersion = LookUp(item, "osVersion");
        image.releaseType = LookUp(item, "releaseType");
        image.downloaded = LookUp(item, "downloaded").EqualsIgnoreCase(String("true"));
        image.upgradable = LookUp(item, "upgradable").EqualsIgnoreCase(String("true"));
        images.Push(image);
    }
    return true;
}

EmulatorClient::EmulatorClient(const Configuration& usedConfiguration, const Event* cancellationEvent) noexcept
    : configuration(usedConfiguration), cancellation(cancellationEvent) {
}

EmulatorOutcome EmulatorClient::Run(const Array<String>& arguments, uint32_t timeoutMilliseconds) const {
    EmulatorOutcome outcome;
    const String program = configuration.EmulatorPath();
    if (configuration.devecoHome.IsEmpty() || program.IsEmpty() || !FileExists(program)) {
        outcome.problem = missingProgramProblem;
        return outcome;
    }

    ProcessRequest request;
    request.program = program;
    request.arguments = arguments;
    request.timeoutMilliseconds = timeoutMilliseconds;
    request.cancelEvent = cancellation != nullptr ? cancellation->Handle() : nullptr;
    request.keepChildrenAlive = true;
    // The Windows installer otherwise sends refusal messages only to a
    // debugger. Scope console logging to this child, never to -imageList.
    const bool installing = !arguments.IsEmpty() && arguments[0] == "-install";
    if (installing) {
        request.environment.Push(EnvironmentEntry{"QT_FORCE_STDERR_LOGGING", "1"});
        request.environment.Push(EnvironmentEntry{"QT_LOGGING_TO_CONSOLE", "1"});
    }
    const ProcessResult result = RunProcess(request);
    outcome.started = result.started;
    outcome.output = result.output;

    if (result.status == ProcessStatus::StartFailed) {
        outcome.problem = String("The emulator program could not be started: ") + DescribeSystemError(result.systemError);
        return outcome;
    }
    if (result.status == ProcessStatus::TimedOut) {
        outcome.problem = String::Format("The emulator program did not answer within %u seconds.", timeoutMilliseconds / 1000);
        return outcome;
    }
    if (result.status == ProcessStatus::Cancelled) {
        outcome.problem = "The operation was cancelled.";
        return outcome;
    }

    if (result.outputTruncated) {
        outcome.problem = "The emulator output was truncated. Its result cannot be verified.";
        return outcome;
    }
    outcome.completed = true;
    String errorText = result.errorOutput.Trim();
    if (installing && result.exitCode == 0 && !errorText.IsEmpty()) {
        // A network-adapter probe can warn even when the download succeeded.
        // Only discard this specific Qt warning. The caller checks -imageList.
        String diagnostics;
        for (const String& line : errorText.SplitLines()) {
            if (!line.StartsWith("qt.network.monitor: Could not get the INetworkConnection instance for the adapter GUID.")) {
                diagnostics.Append(line);
                diagnostics.AppendCharacter('\n');
            }
        }
        errorText = diagnostics.Trim();
    }
    if (result.exitCode == 0 && errorText.IsEmpty()) {
        outcome.succeeded = true;
        return outcome;
    }
    const String outputText = result.output.Trim();
    String detail = errorText;
    if (detail.IsEmpty()) {
        detail = outputText;
    }
    if (detail.IsEmpty()) {
        detail = String::Format("exit code %u", result.exitCode);
    }
    outcome.problem = String("Emulator: ") + detail;
    return outcome;
}

bool EmulatorClient::ListInstances(Array<EmulatorInstance>& instances, String& problem, uint32_t timeoutMilliseconds) const {
    instances.Clear();
    problem.Clear();
    Array<String> arguments;
    arguments.Push(String("-list"));
    arguments.Push(String("-details"));
    if (!configuration.emulatorInstancePath.IsEmpty()) {
        arguments.Push(String("-instancePath"));
        arguments.Push(configuration.emulatorInstancePath);
    }
    if (!timeoutMilliseconds) {
        problem = "Timed out before checking the emulator state.";
        return false;
    }
    const EmulatorOutcome outcome = Run(arguments, timeoutMilliseconds);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (!ParseEmulatorInstances(outcome.output, instances)) {
        problem = "The list of emulators could not be read.";
        return false;
    }
    return true;
}

bool EmulatorClient::FindInstance(const String& name, bool& found, EmulatorInstance& instance, String& problem,
                                  uint32_t timeoutMilliseconds) const {
    found = false;
    instance = EmulatorInstance();
    problem.Clear();
    Array<EmulatorInstance> instances;
    if (!ListInstances(instances, problem, timeoutMilliseconds)) {
        return false;
    }
    for (size_t i = 0; i < instances.Count(); ++i) {
        if (instances[i].name == name) {
            if (found) {
                problem = "Multiple emulator instances have the same name.";
                return false;
            }
            instance = instances[i];
            found = true;
        }
    }
    return true;
}

bool EmulatorClient::ListImages(const String& deviceType, Array<EmulatorImage>& images, String& problem) const {
    images.Clear();
    problem.Clear();
    Array<String> arguments;
    arguments.Push(String("-imageList"));
    if (!deviceType.IsEmpty()) {
        arguments.Push(String("-deviceType"));
        arguments.Push(deviceType);
    }
    if (!configuration.emulatorImageRoot.IsEmpty()) {
        arguments.Push(String("-imageRoot"));
        arguments.Push(configuration.emulatorImageRoot);
    }
    const EmulatorOutcome outcome = Run(arguments, 60000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (!ParseEmulatorImages(outcome.output, images)) {
        problem = "The list of emulator images could not be read.";
        return false;
    }
    return true;
}

bool EmulatorClient::Create(const EmulatorCreateRequest& request, String& problem) const {
    problem.Clear();
    if (!IsValidEmulatorName(request.name)) {
        problem = invalidNameProblem;
        return false;
    }
    if (!IsValidNewName(request.name)) {
        problem = "The name of a new emulator can contain only the letters A to Z, digits, spaces and underscores.";
        return false;
    }
    bool found = false;
    EmulatorInstance existing;
    if (!FindInstance(request.name, found, existing, problem)) {
        return false;
    }
    if (found) {
        problem = String("An emulator named ") + request.name + String(" exists already.");
        return false;
    }

    Array<String> arguments;
    arguments.Push(String("-create"));
    arguments.Push(request.name);
    arguments.Push(String("-deviceType"));
    arguments.Push(request.deviceType);
    arguments.Push(String("-osVersion"));
    arguments.Push(request.osVersion);
    if (!configuration.emulatorInstancePath.IsEmpty()) {
        arguments.Push(String("-instancePath"));
        arguments.Push(configuration.emulatorInstancePath);
    }
    if (!configuration.emulatorImageRoot.IsEmpty()) {
        arguments.Push(String("-imageRoot"));
        arguments.Push(configuration.emulatorImageRoot);
    }
    if (!request.screenProfile.IsEmpty()) {
        arguments.Push(String("-screenProfile"));
        arguments.Push(request.screenProfile);
    }
    if (request.storageGigabytes > 0) {
        arguments.Push(String("-storage"));
        arguments.Push(String::FromInteger(request.storageGigabytes));
    }
    if (request.memoryGigabytes > 0) {
        arguments.Push(String("-memory"));
        arguments.Push(String::FromInteger(request.memoryGigabytes));
    }
    const EmulatorOutcome outcome = Run(arguments, 120000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }

    EmulatorInstance created;
    if (!FindInstance(request.name, found, created, problem)) {
        return false;
    }
    if (!found) {
        problem =
            "The emulator was not created and the program gave no reason. The usual cause is a missing image: check "
            "emulator_list with images=true and download the image in DevEco Studio under Tools > Device Manager.";
        return false;
    }
    return true;
}

bool EmulatorClient::Delete(const String& name, String& problem) const {
    problem.Clear();
    if (!IsValidEmulatorName(name)) {
        problem = invalidNameProblem;
        return false;
    }
    bool found = false;
    EmulatorInstance instance;
    if (!FindInstance(name, found, instance, problem)) {
        return false;
    }
    if (!found) {
        problem = String("No emulator is named ") + name + String(".");
        return false;
    }
    if (!instance.runningKnown) {
        problem = String("Cannot verify that the emulator ") + name + " is stopped. Nothing was deleted.";
        return false;
    }
    if (instance.running) {
        problem = String("The emulator ") + name + String(" is running. Stop it first with emulator_stop.");
        return false;
    }

    Array<String> arguments;
    arguments.Push(String("-delete"));
    arguments.Push(name);
    if (!configuration.emulatorInstancePath.IsEmpty()) {
        arguments.Push(String("-instancePath"));
        arguments.Push(configuration.emulatorInstancePath);
    }
    arguments.Push(String("-force"));
    const EmulatorOutcome outcome = Run(arguments, 60000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }

    EmulatorInstance remaining;
    if (!FindInstance(name, found, remaining, problem)) {
        return false;
    }
    if (found) {
        problem = String("The emulator ") + name + String(" could not be deleted.");
        return false;
    }
    return true;
}

bool EmulatorClient::Start(const EmulatorStartRequest& request, String& problem) const {
    problem.Clear();
    if (!IsValidEmulatorName(request.name)) {
        problem = invalidNameProblem;
        return false;
    }
    bool found = false;
    EmulatorInstance instance;
    if (!FindInstance(request.name, found, instance, problem)) {
        return false;
    }
    if (!found) {
        problem = String("No emulator is named ") + request.name + String(".");
        return false;
    }
    if (instance.runningKnown && instance.running) {
        problem = String("The emulator ") + request.name + String(" is running already.");
        return false;
    }
    if (request.hdcPort != 0 && (request.hdcPort < 10000 || request.hdcPort > 16555)) {
        problem = "The hdc port must be between 10000 and 16555.";
        return false;
    }

    const String program = configuration.EmulatorPath();
    if (configuration.devecoHome.IsEmpty() || program.IsEmpty() || !FileExists(program)) {
        problem = missingProgramProblem;
        return false;
    }

    ProcessRequest process;
    process.program = program;
    process.arguments.Push(String("-start"));
    process.arguments.Push(request.name);
    if (!configuration.emulatorInstancePath.IsEmpty()) {
        process.arguments.Push(String("-instancePath"));
        process.arguments.Push(configuration.emulatorInstancePath);
    }
    if (!configuration.emulatorImageRoot.IsEmpty()) {
        process.arguments.Push(String("-imageRoot"));
        process.arguments.Push(configuration.emulatorImageRoot);
    }
    if (request.hdcPort != 0) {
        process.arguments.Push(String("-hdcport"));
        process.arguments.Push(String::FromInteger(request.hdcPort));
    }
    if (request.coldBoot) {
        process.arguments.Push(String("-bootMode"));
        process.arguments.Push(String("coldboot"));
    }
    if (request.withoutWindow) {
        process.arguments.Push(String("-noWindow"));
    }
    process.cancelEvent = cancellation != nullptr ? cancellation->Handle() : nullptr;

    const DetachedResult result = StartDetachedProcess(process, 5000);
    if (!result.started) {
        problem = String("The emulator program could not be started: ") + DescribeSystemError(result.systemError);
        return false;
    }
    if (result.exitedEarly && result.exitCode != 0) {
        problem = String("The emulator ") + request.name + String(" did not start.");
        problem.Append(
            " The usual causes are a missing image or the HarmonyOS software agreement, which the user must read and "
            "accept: run Emulator.exe -license in a terminal, or start the emulator once in DevEco Studio.");
        return false;
    }
    return true;
}

bool EmulatorClient::Stop(const String& name, uint32_t timeoutMilliseconds, String& problem, const EmulatorControlTarget* target) const {
    const uint64_t deadline = GetTickCount64() + timeoutMilliseconds;
    const auto remaining = [deadline]() -> uint32_t {
        const uint64_t now = GetTickCount64();
        return now < deadline ? static_cast<uint32_t>(deadline - now) : 0;
    };
    problem.Clear();
    if (!IsValidEmulatorName(name)) {
        problem = invalidNameProblem;
        return false;
    }
    bool found = false;
    EmulatorInstance instance;
    if (!FindInstance(name, found, instance, problem, remaining())) {
        return false;
    }
    if (!found) {
        problem = String("No emulator is named ") + name + String(".");
        return false;
    }
    if (!instance.runningKnown) {
        problem = String("Cannot verify the running state of the emulator ") + name + ".";
        return false;
    }
    if (!instance.running) {
        problem = String("The emulator ") + name + String(" is not running.");
        return false;
    }

    if (target != nullptr) {
        int64_t pid = 0;
        if ((instance.hdcPort != 0 && target->serial != String("127.0.0.1:") + String::FromInteger(instance.hdcPort)) ||
            !target->findOwner || !IsDeviceOfEmulator(target->findOwner, target->serial, name, configuration.EmulatorPath(),
                                                      configuration.emulatorInstancePath, &pid) ||
            pid != target->pid || !target->identity.Verify(problem)) {
            problem = "The device changed before stopping the emulator.";
            return false;
        }
    }
    Array<String> arguments;
    arguments.Push(String("-stop"));
    arguments.Push(name);
    const uint32_t timeout = remaining();
    if (!timeout) {
        problem = "Timed out before stopping the emulator.";
        return false;
    }
    const EmulatorOutcome outcome = Run(arguments, timeout);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    while (const uint32_t left = remaining()) {
        if (!NextPause(cancellation, left > 1000 ? 1000 : left / 2)) {
            problem = "The operation was cancelled.";
            return false;
        }
        if (!FindInstance(name, found, instance, problem, remaining())) {
            return false;
        }
        if (!found || !instance.runningKnown) {
            problem = String("Cannot verify that the emulator ") + name + " stopped.";
            return false;
        }
        if (!remaining()) {
            break;
        }
        if (!instance.running) {
            return true;
        }
    }
    problem = String::Format(
        "The emulator %s is still running after %u seconds.", name.Data(), timeoutMilliseconds / 1000);
    return false;
}

EmulatorOutcome EmulatorClient::Simulate(const String& name, const Array<String>& arguments, uint32_t timeoutMilliseconds) const {
    EmulatorOutcome outcome;
    if (!IsValidEmulatorName(name)) {
        outcome.problem = invalidNameProblem;
        return outcome;
    }
    Array<String> allArguments;
    allArguments.Push(String("-instance"));
    allArguments.Push(name);
    for (size_t i = 0; i < arguments.Count(); ++i) {
        allArguments.Push(arguments[i]);
    }
    return Run(allArguments, timeoutMilliseconds);
}

}  // namespace HarmonyMcp
