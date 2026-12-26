#include "Adapters/AppClient.h"

#include "Core/Path.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr size_t errorPrefixLength = 6;
const char* const notInstalledText = "The app is not installed on the device.";
const char* const unreadableText = "The answer of the device about the app could not be read.";
const char* const deviceErrorPrefix = "error:";

bool IsAsciiLetter(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

bool IsAsciiDigit(char character) noexcept {
    return character >= '0' && character <= '9';
}

bool IsAsciiText(char character) noexcept {
    const unsigned char value = static_cast<unsigned char>(character);
    return value >= 0x20 && value <= 0x7E;
}

bool IsNameCharacter(char character) noexcept {
    return IsAsciiLetter(character) || IsAsciiDigit(character) || character == '_' || character == '.';
}

bool IsComponentCharacter(char character) noexcept {
    return IsNameCharacter(character) || character == '-';
}

const JsonValue& MemberOf(const JsonValue& object, const char* name) {
    static const JsonValue missing;
    const JsonValue* member = object.Find(String(name));
    if (member == nullptr) {
        return missing;
    }
    return *member;
}

void AppendWords(const String& text, Array<String>& words) {
    String word;
    for (size_t i = 0; i < text.Length(); ++i) {
        const char character = text[i];
        if (character == ' ' || character == '\t' || character == '\r' || character == '\n') {
            if (!word.IsEmpty()) {
                words.Push(word);
                word.Clear();
            }
            continue;
        }
        word.AppendCharacter(character);
    }
    if (!word.IsEmpty()) {
        words.Push(word);
    }
}

// The ids of "pidof": numbers between spaces and line ends.
bool ParseProcessIds(const HdcOutcome& outcome, Array<int64_t>& processIds, String& problem) {
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    // pidof returns 1 without output when there are no matching processes.
    if (outcome.shellExitCode == 1 && outcome.output.Trim().IsEmpty()) {
        return true;
    }
    if (outcome.shellExitCode != 0) {
        problem = "Cannot confirm the status of pidof on the device.";
        return false;
    }
    Array<String> words;
    AppendWords(outcome.output, words);
    Array<int64_t> parsed;
    for (const String& word : words) {
        int64_t processIdentifier = 0;
        if (word.IsEmpty() || word[0] < '1' || word[0] > '9' || !word.ParseInteger(processIdentifier) ||
            processIdentifier <= 0 || processIdentifier > 2147483647) {
            problem = "Invalid process list returned by pidof.";
            return false;
        }
        parsed.Push(processIdentifier);
    }
    processIds = Move(parsed);
    return true;
}

bool ConfirmedCommand(const HdcOutcome& outcome, const String& expected) {
    if (!outcome.succeeded || outcome.shellExitCode != 0) {
        return false;
    }
    bool found = false;
    for (const String& raw : outcome.output.SplitLines()) {
        const String line = raw.Trim();
        if (line.StartsWith("error:") || line.StartsWith("Error Code:") || line.StartsWith("[Fail]")) {
            return false;
        }
        if (line == expected || line == expected + ".") {
            found = true;
        }
    }
    return found;
}

String DeviceFailureText(const String& output) {
    const String description = DescribeDeviceError(output);
    if (!description.IsEmpty()) {
        return description;
    }
    return output.Trim();
}

String CommandFailure(const HdcOutcome& outcome) {
    if (outcome.shellExitCode < 0) {
        return "The device did not return a command status.";
    }
    if (outcome.shellExitCode != 0) {
        return String("Device command failed with exit code ") + String::FromInteger(outcome.shellExitCode) +
            ". " + DeviceFailureText(outcome.output);
    }
    return DeviceFailureText(outcome.output);
}

}  // namespace

bool IsValidBundleName(const String& name) noexcept {
    const size_t length = name.Length();
    if (length == 0 || length > 128) {
        return false;
    }
    if (!IsAsciiText(name[0]) || !IsAsciiLetter(name[0])) {
        return false;
    }
    for (size_t i = 1; i < length; ++i) {
        const char character = name[i];
        if (!IsAsciiText(character) || !IsNameCharacter(character)) {
            return false;
        }
    }
    return true;
}

bool IsValidComponentName(const String& name) noexcept {
    const size_t length = name.Length();
    if (length == 0 || length > 128) {
        return false;
    }
    if (!IsAsciiText(name[0]) || !(IsAsciiLetter(name[0]) || name[0] == '_')) {
        return false;
    }
    for (size_t i = 1; i < length; ++i) {
        const char character = name[i];
        if (!IsAsciiText(character) || !IsComponentCharacter(character)) {
            return false;
        }
    }
    return true;
}

String DescribeDeviceError(const String& output) {
    const String trimmed = output.Trim();
    if (!trimmed.StartsWith(String(deviceErrorPrefix))) {
        return String();
    }
    const Array<String> lines = trimmed.SplitLines();
    Array<String> parts;
    for (size_t i = 0; i < lines.Count(); ++i) {
        String line = lines[i].Trim();
        if (line.IsEmpty()) {
            continue;
        }
        if (line.StartsWith(String("Try the following"))) {
            break;
        }
        if (line.StartsWith(String(deviceErrorPrefix))) {
            line = line.Substring(errorPrefixLength).Trim();
        }
        parts.Push(line);
    }
    if (parts.Count() > 1) {
        parts.RemoveAt(0);
    }
    String description;
    for (size_t i = 0; i < parts.Count(); ++i) {
        if (i > 0) {
            description.AppendCharacter(' ');
        }
        description.Append(parts[i]);
    }
    return description;
}

bool IsScreenLockedError(const String& output) {
    // A case name, assertion message or stack trace can contain the very
    // same number. Never re-run a suite that has begun producing a report.
    if (output.Contains("OHOS_REPORT_") || output.Contains("TestFinished-") ||
        output.Contains("start ability successfully") || output.Contains("user test finished")) {
        return false;
    }
    const String prefix("Error Code:");
    const String locked("10106102");
    for (const auto& raw : output.SplitLines()) {
        const String line = raw.Trim();
        if (line.StartsWith(prefix)) {
            const String value = line.Substring(prefix.Length()).Trim();
            return value == locked || (value.StartsWith(locked) && value.Length() > locked.Length() &&
                (value[locked.Length()] == ' ' || value[locked.Length()] == '\t') &&
                value.Substring(locked.Length()).Trim().StartsWith("Error Message:"));
        }
    }
    return false;
}

bool ParseAppDetails(const String& output, AppDetails& details, String& problem) {
    details = AppDetails();
    problem.Clear();
    const String trimmed = output.Trim();
    if (trimmed.StartsWith(String(deviceErrorPrefix))) {
        problem = String(notInstalledText);
        return false;
    }
    const size_t openIndex = trimmed.IndexOf(String("{"));
    const size_t closeIndex = trimmed.LastIndexOf('}');
    if (openIndex == String::notFound || closeIndex == String::notFound || closeIndex < openIndex) {
        problem = String(unreadableText);
        return false;
    }
    const String jsonText = trimmed.Substring(openIndex, closeIndex - openIndex + 1);
    JsonValue parsed;
    JsonParseError parseError;
    if (!ParseJson(jsonText, parsed, parseError)) {
        problem = String(unreadableText);
        return false;
    }
    if (!parsed.IsObject()) {
        problem = String(unreadableText);
        return false;
    }

    details.bundleName = MemberOf(parsed, "name").AsText();
    details.versionName = MemberOf(parsed, "versionName").AsText();
    details.versionCode = MemberOf(parsed, "versionCode").AsInteger();
    details.vendor = MemberOf(parsed, "vendor").AsText();
    details.entryModule = MemberOf(parsed, "entryModuleName").AsText();
    details.installTime = MemberOf(parsed, "installTime").AsInteger();
    details.updateTime = MemberOf(parsed, "updateTime").AsInteger();

    const JsonValue& requiredPermissions = MemberOf(parsed, "reqPermissions");
    if (requiredPermissions.IsArray()) {
        for (size_t i = 0; i < requiredPermissions.Count(); ++i) {
            const JsonValue& item = requiredPermissions.ItemAt(i);
            if (item.IsText()) {
                details.permissions.Push(item.AsText());
            }
        }
    }

    const JsonValue& applicationInfo = MemberOf(parsed, "applicationInfo");
    if (applicationInfo.IsObject()) {
        details.isDebug = applicationInfo.GetBoolean("debug", false);
        details.isSystemApp = applicationInfo.GetBoolean("isSystemApp", false);
        details.compatibleApiVersion = applicationInfo.GetInteger("apiCompatibleVersion", 0) % 1000;
        details.targetApiVersion = applicationInfo.GetInteger("apiTargetVersion", 0) % 1000;
    }

    String firstMainAbility;
    bool entryMainAbilityFound = false;
    const JsonValue& moduleInfos = MemberOf(parsed, "hapModuleInfos");
    if (moduleInfos.IsArray()) {
        for (size_t i = 0; i < moduleInfos.Count(); ++i) {
            const JsonValue& moduleInfo = moduleInfos.ItemAt(i);
            if (!moduleInfo.IsObject()) {
                continue;
            }
            const String moduleName = moduleInfo.GetText("name");
            if (!moduleName.IsEmpty()) {
                details.modules.Push(moduleName);
            }
            const String moduleAbility = moduleInfo.GetText("mainAbility");
            if (!moduleAbility.IsEmpty()) {
                if (firstMainAbility.IsEmpty()) {
                    firstMainAbility = moduleAbility;
                }
                if (!entryMainAbilityFound && moduleName == details.entryModule) {
                    details.mainAbility = moduleAbility;
                    entryMainAbilityFound = true;
                }
            }
            const JsonValue& abilityInfos = MemberOf(moduleInfo, "abilityInfos");
            if (abilityInfos.IsArray()) {
                for (size_t j = 0; j < abilityInfos.Count(); ++j) {
                    const JsonValue& abilityInfo = abilityInfos.ItemAt(j);
                    if (!abilityInfo.IsObject()) {
                        continue;
                    }
                    AppAbility ability;
                    ability.name = abilityInfo.GetText("name");
                    ability.module = abilityInfo.GetText("moduleName");
                    ability.visible = abilityInfo.GetBoolean("visible", false);
                    details.abilities.Push(ability);
                }
            }
        }
    }
    if (!entryMainAbilityFound) {
        details.mainAbility = firstMainAbility;
    }
    return true;
}

AppClient::AppClient(const HdcClient& hdcClient, const String& deviceSerial, const LocalDeviceIdentity* deviceIdentity)
    : client(hdcClient), serial(deviceSerial), identity(deviceIdentity) {
}

bool AppClient::CheckDevice(String& problem) const {
    return identity == nullptr || identity->Verify(problem);
}

bool AppClient::ListApps(Array<String>& bundleNames, String& problem) const {
    bundleNames.Clear();
    problem.Clear();
    const HdcOutcome outcome = client.Shell(serial, String("bm dump -a"), 20000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    const Array<String> lines = outcome.output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (IsValidBundleName(line) && line.Contains(String("."))) {
            bundleNames.Push(line);
        }
    }
    if (bundleNames.IsEmpty()) {
        problem = String("The device did not list its apps: ") + outcome.output.Trim();
        return false;
    }
    return true;
}

bool AppClient::ReadDetails(const String& bundleName, AppDetails& details, String& problem) const {
    problem.Clear();
    if (!IsValidBundleName(bundleName)) {
        problem = String("The name of the app is not valid: ") + bundleName;
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    const HdcOutcome outcome = client.Shell(serial, String("bm dump -n ") + QuoteShellArgument(bundleName), 20000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    if (!ParseAppDetails(outcome.output, details, problem)) {
        if (problem == String(notInstalledText)) {
            problem = String("The app ") + bundleName + String(" is not installed on the device.");
        }
        return false;
    }
    if (details.bundleName != bundleName) {
        details = AppDetails();
        problem = "Device app details did not match the requested bundle.";
        return false;
    }
    return true;
}

bool AppClient::Install(const Array<String>& packagePaths, String& problem) const {
    problem.Clear();
    if (packagePaths.IsEmpty()) {
        problem = String("No package was given.");
        return false;
    }
    const String directory = String("/data/local/tmp/") + MakeUniqueName();
    if (!CheckDevice(problem)) {
        return false;
    }
    // Never reuse or later remove a pre-existing directory. hdc may return success on shell failure.
    const HdcOutcome directoryOutcome = client.Shell(serial, String("mkdir ") + directory + " || echo harmonyMcpMkdirFailed", 15000);
    if (!directoryOutcome.succeeded || directoryOutcome.output.Contains("harmonyMcpMkdirFailed")) {
        problem = directoryOutcome.succeeded ? String("Could not create the package directory: ") + directory : directoryOutcome.problem;
        return false;
    }
    bool sent = true;
    for (size_t i = 0; i < packagePaths.Count(); ++i) {
        String devicePath = directory;
        devicePath.Append("/");
        devicePath.Append(String::FromInteger(static_cast<int64_t>(i)));
        devicePath.Append(ExtensionOf(packagePaths[i]).ToLower());
        if (!CheckDevice(problem)) {
            sent = false;
            break;
        }
        const HdcOutcome sendOutcome = client.SendPath(serial, packagePaths[i], devicePath, 300000, identity);
        if (!sendOutcome.succeeded) {
            problem = sendOutcome.problem;
            sent = false;
            break;
        }
    }
    if (sent && CheckDevice(problem)) {
        const HdcOutcome installOutcome = client.ShellWithStatus(serial, String("bm install -r -p ") + directory, 300000);
        if (!installOutcome.succeeded) {
            problem = installOutcome.problem;
        } else if (!ConfirmedCommand(installOutcome, "install bundle successfully")) {
            problem = String("The app could not be installed: ") + CommandFailure(installOutcome);
        }
    }
    HdcOutcome removed;
    if (CheckDevice(removed.problem)) {
        removed = client.ForCleanup().Shell(serial, String("rm -rf ") + directory + " || echo harmonyMcpCleanupFailed", 3000);
    }
    if (!removed.succeeded || removed.output.Contains("harmonyMcpCleanupFailed")) {
        problem.Append(problem.IsEmpty() ? "Installation succeeded. " : " ");
        problem.Append(String("Could not clean up the package directory: ") + directory);
        if (!removed.problem.IsEmpty()) {
            problem.Append(String(". ") + removed.problem);
        }
    }
    return problem.IsEmpty();
}

bool AppClient::Uninstall(const String& bundleName, bool keepData, String& problem) const {
    problem.Clear();
    if (!IsValidBundleName(bundleName)) {
        problem = String("The name of the app is not valid: ") + bundleName;
        return false;
    }
    String command = String("bm uninstall -n ") + QuoteShellArgument(bundleName);
    if (keepData) {
        command.Append(" -k");
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    const HdcOutcome outcome = client.ShellWithStatus(serial, command, 60000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    if (!ConfirmedCommand(outcome, "uninstall bundle successfully")) {
        problem = String("The app could not be uninstalled: ") + CommandFailure(outcome);
        return false;
    }
    return true;
}

bool AppClient::Stop(const String& bundleName, String& problem, uint32_t timeoutMilliseconds) const {
    problem.Clear();
    if (!IsValidBundleName(bundleName)) {
        problem = String("The name of the app is not valid: ") + bundleName;
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    const HdcOutcome outcome = client.ShellWithStatus(serial, String("aa force-stop ") + QuoteShellArgument(bundleName), timeoutMilliseconds);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    if (!ConfirmedCommand(outcome, "force stop process successfully")) {
        problem = String("The app could not be stopped: ") + CommandFailure(outcome);
        return false;
    }
    return true;
}

bool AppClient::FindProcesses(const String& bundleName, Array<int64_t>& processIds, String& problem) const {
    processIds.Clear();
    problem.Clear();
    if (!IsValidBundleName(bundleName)) {
        problem = String("The name of the app is not valid: ") + bundleName;
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    const HdcOutcome outcome = client.ShellWithStatus(serial, String("pidof ") + QuoteShellArgument(bundleName), 15000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    return ParseProcessIds(outcome, processIds, problem);
}

bool AppClient::Launch(const LaunchRequest& request, LaunchReport& report, String& problem) const {
    problem.Clear();
    if (!IsValidBundleName(request.bundleName)) {
        problem = String("The name of the app is not valid: ") + request.bundleName;
        return false;
    }
    if (!request.abilityName.IsEmpty() && !IsValidComponentName(request.abilityName)) {
        problem = String("The name of the ability is not valid: ") + request.abilityName;
        return false;
    }
    if (!request.moduleName.IsEmpty() && !IsValidComponentName(request.moduleName)) {
        problem = String("The name of the module is not valid: ") + request.moduleName;
        return false;
    }
    for (size_t i = 0; i < request.parameters.Count(); ++i) {
        const LaunchParameter& parameter = request.parameters[i];
        if (!IsValidComponentName(parameter.name)) {
            problem = String("The name of the parameter is not valid: ") + parameter.name;
            return false;
        }
        const JsonKind kind = parameter.value.Kind();
        if (kind != JsonKind::Text && kind != JsonKind::Integer && kind != JsonKind::Boolean) {
            problem = String("Parameters must be texts, integers or booleans: ") + parameter.name;
            return false;
        }
    }
    String abilityName = request.abilityName;
    if (abilityName.IsEmpty()) {
        AppDetails details;
        if (!ReadDetails(request.bundleName, details, problem)) {
            return false;
        }
        abilityName = details.mainAbility;
        if (abilityName.IsEmpty()) {
            problem = String("The app ") + request.bundleName + String(" has no main ability. Name the ability to start.");
            return false;
        }
    }
    if (!IsValidComponentName(abilityName)) {
        problem = "The device returned an invalid main ability.";
        return false;
    }
    String command = String("aa start -a ") + QuoteShellArgument(abilityName) + String(" -b ") + QuoteShellArgument(request.bundleName);
    if (!request.moduleName.IsEmpty()) {
        command.Append(String(" -m ") + QuoteShellArgument(request.moduleName));
    }
    if (!request.uri.IsEmpty()) {
        command.Append(String(" -U ") + QuoteShellArgument(request.uri));
    }
    for (size_t i = 0; i < request.parameters.Count(); ++i) {
        const LaunchParameter& parameter = request.parameters[i];
        const String quotedName = QuoteShellArgument(parameter.name);
        if (parameter.value.Kind() == JsonKind::Text) {
            const String textValue = parameter.value.AsText();
            if (textValue.IsEmpty()) {
                command.Append(String(" --psn ") + quotedName);
            } else {
                command.Append(String(" --ps ") + quotedName + String(" ") + QuoteShellArgument(textValue));
            }
        } else if (parameter.value.Kind() == JsonKind::Integer) {
            command.Append(String(" --pi ") + quotedName + String(" ") +
                String::FromInteger(parameter.value.AsInteger()));
        } else {
            if (parameter.value.AsBoolean()) {
                command.Append(String(" --pb ") + quotedName + String(" true"));
            } else {
                command.Append(String(" --pb ") + quotedName + String(" false"));
            }
        }
    }
    // Resolve the entry point and validate the request before interrupting a running app.
    if (request.restart && !Stop(request.bundleName, problem)) {
        return false;
    }
    report = LaunchReport();
    report.abilityName = abilityName;
    if (!CheckDevice(problem)) {
        return false;
    }
    const uint64_t deadline = GetTickCount64() + 30000;
    HdcOutcome outcome = client.ShellWithStatus(serial, String("power-shell wakeup >/dev/null 2>&1; ") + command, 30000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (IsScreenLockedError(outcome.output)) {
        report.wasLocked = true;
        if (!CheckDevice(problem)) {
            return false;
        }
        const uint64_t now = GetTickCount64();
        if (now >= deadline) {
            problem = "The launch timed out before the lock screen could be dismissed.";
            return false;
        }
        outcome = client.ShellWithStatus(serial, String("uitest uiInput dircFling 2; sleep 2; ") + command, static_cast<uint32_t>(deadline - now));
        if (!outcome.succeeded) {
            problem = outcome.problem;
            return false;
        }
        if (IsScreenLockedError(outcome.output)) {
            problem = String("The screen of the device is locked. Unlock it and try again.");
            return false;
        }
    }
    if (!ConfirmedCommand(outcome, "start ability successfully")) {
        problem = String("The app could not be started: ") + CommandFailure(outcome);
        return false;
    }
    if (!CheckDevice(problem)) {
        return false;
    }
    const HdcOutcome processOutcome = client.ShellWithStatus(serial, String("sleep 1; pidof ") + QuoteShellArgument(request.bundleName), 30000);
    if (!CheckDevice(problem)) {
        return false;
    }
    if (!ParseProcessIds(processOutcome, report.processIds, problem)) {
        problem = String("The start command succeeded, but the process could not be verified. ") + problem;
        return false;
    }
    return true;
}

}  // namespace HarmonyMcp
