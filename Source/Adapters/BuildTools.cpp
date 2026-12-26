#include "Adapters/BuildTools.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

bool IsDigit(char character) {
    return character >= '0' && character <= '9';
}

// Digits [1, 9] right before endIndex, preceded by a colon that leaves more than a drive colon in front.
bool FindDigitGroup(const String& text, size_t endIndex, size_t& digitsStart, size_t& colonIndex) {
    size_t position = endIndex;
    while (position > 0 && IsDigit(text[position - 1])) {
        --position;
    }
    const size_t digitCount = endIndex - position;
    if (digitCount < 1 || digitCount > 9 || position == 0 || text[position - 1] != ':' || position - 1 <= 2) {
        return false;
    }
    digitsStart = position;
    colonIndex = position - 1;
    return true;
}

int64_t ParseDigitGroup(const String& text, size_t startIndex, size_t endIndex) {
    int64_t value = 0;
    for (size_t i = startIndex; i < endIndex; ++i) {
        value = value * 10 + static_cast<int64_t>(text[i] - '0');
    }
    return value;
}

size_t FindLast(const String& text, const String& marker) {
    size_t found = String::notFound;
    size_t position = text.IndexOf(marker, 0);
    while (position != String::notFound) {
        found = position;
        position = text.IndexOf(marker, position + 1);
    }
    return found;
}

String EnvironmentVariable(const wchar_t* name) {
    const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0) {
        return String();
    }
    const size_t capacity = static_cast<size_t>(required) + 1;
    Array<wchar_t> buffer;
    buffer.Reserve(capacity);
    for (size_t i = 0; i < capacity; ++i) {
        buffer.Push(L'\0');
    }
    const DWORD length = GetEnvironmentVariableW(name, buffer.Data(), required);
    if (length == 0 || length >= required) {
        return String();
    }
    return WideToUtf8(buffer.Data(), static_cast<size_t>(length));
}

void AddEnvironment(ProcessRequest& request, const String& name, const String& value) {
    EnvironmentEntry entry;
    entry.name = name;
    entry.value = value;
    request.environment.Push(entry);
}

bool StartsWithDigits8(const String& text) {
    if (text.Length() < 9) {
        return false;
    }
    for (size_t i = 0; i < 8; ++i) {
        if (!IsDigit(text[i])) {
            return false;
        }
    }
    return text[8] == ' ';
}

}  // namespace

ProcessRequest MakeNodeRequest(const Configuration& configuration, const String& scriptPath, const Array<String>& arguments,
                               const String& workingDirectory, const Event* cancellation, uint32_t timeoutMilliseconds) {
    ProcessRequest request;
    request.program = configuration.NodePath();
    request.arguments.Push(scriptPath);
    for (size_t i = 0; i < arguments.Count(); ++i) {
        request.arguments.Push(arguments[i]);
    }
    request.workingDirectory = workingDirectory;
    request.timeoutMilliseconds = timeoutMilliseconds;
    request.cancelEvent = cancellation == nullptr ? nullptr : cancellation->Handle();

    const String javaHome = configuration.JavaHomePath();
    const String nodeHome = ParentOf(configuration.NodePath());
    const String environmentPath = EnvironmentVariable(L"PATH");
    String path = JoinPath(javaHome, String("bin"));
    path.Append(";");
    path.Append(nodeHome);
    path.Append(";");
    path.Append(environmentPath);

    AddEnvironment(request, String("DEVECO_SDK_HOME"), configuration.SdkPath());
    AddEnvironment(request, String("JAVA_HOME"), javaHome);
    AddEnvironment(request, String("NODE_HOME"), nodeHome);
    AddEnvironment(request, String("PATH"), path);
    if (!configuration.cacheRoot.IsEmpty()) {
        AddEnvironment(request, String("USERPROFILE"), JoinPath(configuration.cacheRoot, String("home")));
        AddEnvironment(request, String("HVIGOR_USER_HOME"), JoinPath(configuration.cacheRoot, String("hvigor")));
        AddEnvironment(request, String("npm_config_cache"), JoinPath(configuration.cacheRoot, String("npm")));
    }
    return request;
}

ProcessResult RunNode(const Configuration& configuration, const String& scriptPath, const Array<String>& arguments,
                      const String& workingDirectory, const Event* cancellation, uint32_t timeoutMilliseconds, bool writable) {
    ProcessResult denied;
    denied.systemError = ERROR_ACCESS_DENIED;
    String problem;
    Configuration checked = configuration;
    if (!configuration.cacheRoot.IsEmpty()) {
        const String root = ResolveRealPath(configuration.cacheRoot);
        const char* const names[] = {"home", "hvigor", "npm"};
        for (const char* name : names) {
            String path;
            if (!configuration.PrepareCacheDirectory(name, path, problem) || !SamePath(ParentOf(path), root)) {
                return denied;
            }
        }
        checked.cacheRoot = root;
    } else if (!configuration.allowSystemDrive) {
        return denied;
    }
    String actual;
    const bool allowed = writable ? configuration.CheckWritePath(workingDirectory, actual, problem)
                                  : configuration.CheckReadPath(workingDirectory, actual, problem);
    if (!allowed || !SamePath(actual, workingDirectory) || !DirectoryExists(actual)) {
        return denied;
    }
    return RunProcess(MakeNodeRequest(checked, scriptPath, arguments, actual, cancellation, timeoutMilliseconds));
}

String StripTerminalCodes(const String& text) {
    String result;
    result.Reserve(text.Length());
    size_t i = 0;
    while (i < text.Length()) {
        if (text[i] == '\x1B' && i + 1 < text.Length() && text[i + 1] == '[') {
            size_t position = i + 2;
            while (position < text.Length()) {
                const char character = text[position];
                ++position;
                if (character >= '\x40' && character <= '\x7E') {
                    break;
                }
            }
            i = position;
            continue;
        }
        result.AppendCharacter(text[i]);
        ++i;
    }
    return result;
}

void SplitLocation(const String& text, String& file, int64_t& line, int64_t& column) {
    const String trimmed = text.Trim();
    line = 0;
    column = 0;
    size_t end = trimmed.Length();
    size_t digitsStart = 0;
    size_t colonIndex = 0;
    if (!FindDigitGroup(trimmed, end, digitsStart, colonIndex)) {
        file = trimmed;
        return;
    }
    const int64_t firstGroup = ParseDigitGroup(trimmed, digitsStart, end);
    size_t secondEnd = colonIndex;
    size_t secondDigitsStart = 0;
    size_t secondColon = 0;
    if (FindDigitGroup(trimmed, secondEnd, secondDigitsStart, secondColon)) {
        line = ParseDigitGroup(trimmed, secondDigitsStart, secondEnd);
        column = firstGroup;
        file = trimmed.Substring(0, secondColon);
        return;
    }
    line = firstGroup;
    file = trimmed.Substring(0, colonIndex);
}

BuildReport ParseBuildOutput(const String& output, const String& errorOutput, bool exitedWithZero) {
    const String strippedOutput = StripTerminalCodes(output);
    const String strippedError = StripTerminalCodes(errorOutput);

    BuildReport report;
    bool sawSuccess = false;
    bool sawFailure = false;
    const String successMarker("BUILD SUCCESSFUL in ");
    const String failureMarker("BUILD FAILED in ");

    Array<BuildProblem> collected;
    size_t openProblem = String::notFound;
    String pendingCode;
    String pendingHeading;
    String warningLocation;

    auto addProblem = [&](BuildProblem& problem) -> size_t {
        for (size_t i = 0; i < collected.Count(); ++i) {
            const BuildProblem& existing = collected[i];
            if (existing.severity == problem.severity && existing.code == problem.code &&
                existing.message == problem.message && existing.file == problem.file &&
                existing.line == problem.line && existing.column == problem.column) {
                return String::notFound;
            }
        }
        collected.Push(problem);
        return collected.Count() - 1;
    };

    Array<String> lines = strippedOutput.SplitLines();
    const size_t firstErrorLine = lines.Count();
    for (String& line : strippedError.SplitLines()) {
        lines.Push(Move(line));
    }
    for (size_t lineIndex = 0; lineIndex < lines.Count(); ++lineIndex) {
        if (lineIndex == firstErrorLine) {
            // A continuation cannot be matched across separately captured pipes.
            openProblem = String::notFound;
            pendingCode.Clear();
            pendingHeading.Clear();
            warningLocation.Clear();
        }
        String text = lines[lineIndex].Trim();
        if (text.IsEmpty()) {
            continue;
        }
        const String hvigorPrefix("> hvigor ");
        if (text.StartsWith(hvigorPrefix)) {
            text = text.Substring(hvigorPrefix.Length()).Trim();
        }
        const String summary = text.StartsWith("ERROR: ") ? text.Substring(7).Trim() : text;
        if (summary == "BUILD FAILED" || summary.StartsWith(failureMarker)) {
            sawFailure = true;
            report.duration = summary.Substring(failureMarker.Length()).Trim();
            continue;
        }
        if (text == "BUILD SUCCESSFUL" || text.StartsWith(successMarker)) {
            sawSuccess = true;
            if (!sawFailure) {
                report.duration = text.Substring(successMarker.Length()).Trim();
            }
            continue;
        }
        if (text.StartsWith("ERROR: ") || text.StartsWith("Error Message: ") ||
            text.Contains(": error: ") || text.Contains(": fatal error: ")) {
            warningLocation.Clear();
        }

        // 1. A pending ArkTS warning location from the previous line.
        if (!warningLocation.IsEmpty()) {
            BuildProblem problem;
            problem.severity = String("warning");
            problem.message = text;
            SplitLocation(warningLocation, problem.file, problem.line, problem.column);
            addProblem(problem);
            warningLocation.Clear();
            continue;
        }

        // 2. Mark the line for an ArkTS warning location.
        const String arktsWarningMarker("ArkTS:WARN File: ");
        const size_t arktsWarningIndex = text.IndexOf(arktsWarningMarker);
        if (arktsWarningIndex != String::notFound) {
            warningLocation = text.Substring(arktsWarningIndex + arktsWarningMarker.Length()).Trim();
            continue;
        }

        // 3. A compiler line with a location.
        const String errorMarker(": error: ");
        const String fatalMarker(": fatal error: ");
        const String warningMarker(": warning: ");
        const size_t errorIndex = text.IndexOf(errorMarker);
        const size_t fatalIndex = text.IndexOf(fatalMarker);
        const size_t warningIndex = text.IndexOf(warningMarker);
        size_t markerIndex = String::notFound;
        size_t markerLength = 0;
        bool markerIsWarning = false;
        if (errorIndex != String::notFound) {
            markerIndex = errorIndex;
            markerLength = errorMarker.Length();
        }
        if (fatalIndex != String::notFound && (markerIndex == String::notFound || fatalIndex < markerIndex)) {
            markerIndex = fatalIndex;
            markerLength = fatalMarker.Length();
        }
        if (warningIndex != String::notFound && (markerIndex == String::notFound || warningIndex < markerIndex)) {
            markerIndex = warningIndex;
            markerLength = warningMarker.Length();
            markerIsWarning = true;
        }
        if (markerIndex != String::notFound) {
            BuildProblem problem;
            problem.severity = markerIsWarning ? String("warning") : String("error");
            SplitLocation(text.Substring(0, markerIndex), problem.file, problem.line, problem.column);
            problem.message = text.Substring(markerIndex + markerLength);
            const String driver = FileNameOf(text.Substring(0, markerIndex)).ToLower();
            const bool diagnostic = driver == "clang" || driver == "clang++" || driver == "ld.lld" || driver == "lld" ||
                driver == "clang.exe" || driver == "clang++.exe" || driver == "ld.lld.exe" || driver == "lld.exe";
            if (problem.line > 0 || (!markerIsWarning && diagnostic)) {
                addProblem(problem);
                openProblem = String::notFound;
                continue;
            }
            if (markerIsWarning) {
                continue;
            }
        }

        // 4. A hvigor error heading.
        size_t errorLabelIndex = String::notFound;
        if (text.StartsWith(String("ERROR: "))) {
            errorLabelIndex = 0;
        } else {
            size_t prefixEnd = 0;
            while (prefixEnd < text.Length() && IsDigit(text[prefixEnd])) {
                ++prefixEnd;
            }
            if (prefixEnd > 0 && prefixEnd + 1 < text.Length() && text[prefixEnd] == ' ' &&
                text[prefixEnd + 1] == 'E' && text.IndexOf(String("ERROR: "), prefixEnd + 1) == prefixEnd + 1) {
                errorLabelIndex = prefixEnd + 1;
            }
        }
        if (errorLabelIndex != String::notFound) {
            sawFailure = true;
            const String rest = text.Substring(errorLabelIndex + 7).Trim();
            openProblem = String::notFound;
            if (rest.StartsWith(String("Failed :")) || rest.StartsWith(String("BUILD FAILED"))) {
                continue;
            }
            if (StartsWithDigits8(rest)) {
                pendingCode = rest.Substring(0, 8);
                pendingHeading = rest.Substring(8).Trim();
            } else {
                pendingCode.Clear();
                pendingHeading = rest;
            }
            continue;
        }

        // 5. A separate error code line.
        const String codeLabel("Error Code: ");
        if (text.StartsWith(codeLabel)) {
            pendingCode = text.Substring(codeLabel.Length()).Trim();
            continue;
        }

        // 6. A message line, with or without a location.
        const String messageLabel("Error Message: ");
        if (text.StartsWith(messageLabel)) {
            const String rest = text.Substring(messageLabel.Length());
            const String lowerRest = rest.ToLower();
            const size_t position = FindLast(lowerRest, String(" at file: "));
            BuildProblem problem;
            problem.severity = String("error");
            problem.code = pendingCode;
            if (position != String::notFound) {
                problem.message = rest.Substring(0, position).Trim();
                SplitLocation(rest.Substring(position + 10), problem.file, problem.line, problem.column);
                addProblem(problem);
            } else {
                problem.message = rest.Trim();
                const size_t addedIndex = addProblem(problem);
                openProblem = addedIndex;
            }
            pendingCode.Clear();
            pendingHeading.Clear();
            continue;
        }

        // 7. A continuation line with the location of the open problem.
        if (openProblem != String::notFound) {
            const String lowerText = text.ToLower();
            const size_t markerPosition = lowerText.IndexOf(String(" at file: "));
            if (markerPosition != String::notFound || lowerText.StartsWith(String("at file: "))) {
                const size_t markerStart = markerPosition != String::notFound
                    ? markerPosition
                    : static_cast<size_t>(0);
                const String before = text.Substring(0, markerStart).Trim();
                if (!before.IsEmpty()) {
                    collected[openProblem].message.Append(" ");
                    collected[openProblem].message.Append(before);
                }
                const size_t locationStart = markerPosition != String::notFound
                    ? markerPosition + 10
                    : static_cast<size_t>(9);
                String location;
                int64_t locationLine = 0;
                int64_t locationColumn = 0;
                SplitLocation(text.Substring(locationStart), location, locationLine, locationColumn);
                collected[openProblem].file = location;
                collected[openProblem].line = locationLine;
                collected[openProblem].column = locationColumn;
                openProblem = String::notFound;
                continue;
            }
        }

        // 8. A hvigor warning.
        const String warnLabel("WARN: ");
        if (text.StartsWith(warnLabel)) {
            const String rest = text.Substring(warnLabel.Length()).Trim();
            if (rest.IsEmpty() || rest.StartsWith(String("WARN:")) || rest.StartsWith(String("ArkTS:")) ||
                rest.StartsWith(String("When performing compilation")) ||
                rest.StartsWith(String("Can not getEventById"))) {
                continue;
            }
            BuildProblem problem;
            problem.severity = String("warning");
            problem.message = rest;
            addProblem(problem);
            continue;
        }
    }

    bool hasError = false;
    for (size_t i = 0; i < collected.Count(); ++i) {
        if (collected[i].severity == String("error")) {
            hasError = true;
            break;
        }
    }
    // The streams have no common ordering. Conflicting summaries or explicit
    // compiler errors cannot authorize selection and installation of packages.
    report.explicitFailure = sawFailure || hasError;
    report.succeeded = exitedWithZero && sawSuccess && !report.explicitFailure;
    if (!report.succeeded && !hasError) {
        BuildProblem problem;
        problem.severity = String("error");
        problem.code = pendingCode;
        problem.message = pendingHeading.IsEmpty()
            ? String("The build failed without a known error message.")
            : pendingHeading;
        collected.Push(problem);
    }

    for (size_t i = 0; i < collected.Count(); ++i) {
        if (collected[i].severity == String("error")) {
            report.problems.Push(collected[i]);
            ++report.errorCount;
        }
    }
    for (size_t i = 0; i < collected.Count(); ++i) {
        if (collected[i].severity != String("error")) {
            report.problems.Push(collected[i]);
        }
        if (collected[i].severity == String("warning")) {
            ++report.warningCount;
        }
    }
    return report;
}

bool ParseLintReport(const String& reportText, Array<BuildProblem>& problems) {
    problems.Clear();
    JsonValue root;
    JsonParseError error;
    if (!ParseJson(reportText, root, error)) {
        return false;
    }
    if (!root.IsArray()) {
        return false;
    }
    Array<BuildProblem> validated;
    for (size_t i = 0; i < root.Count(); ++i) {
        const JsonValue& item = root.ItemAt(i);
        const String file = item.GetText(String("filePath"));
        const JsonValue* messages = item.Find(String("messages"));
        if (file.Trim().IsEmpty() || messages == nullptr || !messages->IsArray()) {
            return false;
        }
        for (size_t j = 0; j < messages->Count(); ++j) {
            const JsonValue& message = messages->ItemAt(j);
            BuildProblem problem;
            String severity = message.GetText(String("severity"));
            if (severity == String("warn")) {
                severity = String("warning");
            }
            const JsonValue* line = message.Find("line");
            const JsonValue* column = message.Find("column");
            const JsonValue* rule = message.Find("rule");
            if ((severity != "error" && severity != "warning" && severity != "suggestion") ||
                !line || !line->IsInteger() || line->AsInteger() < 0 ||
                !column || !column->IsInteger() || column->AsInteger() < 0 ||
                message.GetText("message").Trim().IsEmpty() || !rule || !rule->IsText()) {
                return false;
            }
            problem.severity = severity;
            problem.code = message.GetText(String("rule"));
            problem.message = message.GetText(String("message"));
            problem.file = file;
            problem.line = message.GetInteger(String("line"));
            problem.column = message.GetInteger(String("column"));
            validated.Push(Move(problem));
        }
    }
    problems = Move(validated);
    return true;
}

Array<InstalledDependency> ParseDependencyList(const String& output) {
    Array<InstalledDependency> dependencies;
    const String stripped = StripTerminalCodes(output);
    const String marker("\xE2\x94\x80\xE2\x94\x80 ");
    const Array<String> lines = stripped.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        const size_t markerIndex = line.IndexOf(marker);
        if (markerIndex == String::notFound) {
            continue;
        }
        const String entry = line.Substring(markerIndex + marker.Length()).Trim();
        if (entry.IsEmpty()) {
            continue;
        }
        InstalledDependency dependency;
        const size_t spaceIndex = entry.LastIndexOf(' ');
        if (spaceIndex == String::notFound) {
            dependency.name = entry;
        } else {
            dependency.name = entry.Substring(0, spaceIndex).Trim();
            dependency.version = entry.Substring(spaceIndex + 1).Trim();
        }
        dependencies.Push(dependency);
    }
    return dependencies;
}

String ParseOhpmError(const String& output, const String& errorOutput) {
    String combined = errorOutput;
    combined.Append("\n");
    combined.Append(output);
    combined = StripTerminalCodes(combined);

    String message;
    String originalError;
    bool hasMessage = false;
    bool hasOriginal = false;
    const Array<String> lines = combined.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        String line = lines[i].Trim();
        const String messageLabel("Error Message: ");
        if (!hasMessage && line.StartsWith(messageLabel)) {
            message = line.Substring(messageLabel.Length()).Trim();
            hasMessage = true;
        }
        const String originalLabel("Original Error: ");
        const size_t originalIndex = line.IndexOf(originalLabel);
        if (!hasOriginal && originalIndex != String::notFound) {
            originalError = line.Substring(originalIndex + originalLabel.Length()).Trim();
            hasOriginal = true;
        }
    }
    if (hasMessage && hasOriginal) {
        String result = message;
        result.Append(" - ");
        result.Append(originalError);
        return result;
    }
    if (hasMessage) {
        return message;
    }
    if (hasOriginal) {
        return originalError;
    }
    const String errorLabel("ohpm ERROR: ");
    const size_t errorIndex = combined.IndexOf(errorLabel);
    if (errorIndex != String::notFound) {
        const String rest = combined.Substring(errorIndex + errorLabel.Length());
        const Array<String> restLines = rest.SplitLines();
        return restLines.Count() > 0 ? restLines[0].Trim() : String();
    }
    return String();
}

JsonValue ProblemsToJson(const Array<BuildProblem>& problems, size_t limit) {
    JsonValue array = JsonValue::NewArray();
    for (size_t i = 0; i < problems.Count() && i < limit; ++i) {
        const BuildProblem& problem = problems[i];
        JsonValue item = JsonValue::NewObject();
        item.SetText(String("severity"), problem.severity);
        item.SetText(String("message"), problem.message);
        if (!problem.code.IsEmpty()) {
            item.SetText(String("code"), problem.code);
        }
        if (!problem.file.IsEmpty()) {
            item.SetText(String("file"), problem.file);
        }
        if (problem.line > 0) {
            item.SetInteger(String("line"), problem.line);
        }
        if (problem.column > 0) {
            item.SetInteger(String("column"), problem.column);
        }
        array.Push(item);
    }
    return array;
}

}  // namespace HarmonyMcp
