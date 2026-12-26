#include "Adapters/DeviceLog.h"

#include <string.h>

namespace HarmonyMcp {

namespace {

const char* const levelNames[] = {"debug", "info", "warn", "error", "fatal"};
const char* const levelLetters[] = {"D", "I", "W", "E", "F"};
const size_t levelCount = 5;
const size_t maximumLineBytes = 2000;
const size_t maximumStackLines = 60;
const size_t maximumProcessIds = 5;
const size_t crashFileNameLimit = 300;
const size_t maximumCrashFileBytes = 200000;
const char* const crashDirectory = "/data/log/faultlog/faultlogger";

bool IsDigit(char character) noexcept {
    return character >= '0' && character <= '9';
}

bool IsLetter(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

// True when byteCount bytes of text end inside a UTF-8 sequence.
bool CutInsideCharacter(const String& text, size_t byteCount) noexcept {
    if (byteCount == 0 || byteCount >= text.Length()) {
        return false;
    }
    return (static_cast<unsigned char>(text[byteCount]) & 0xC0) == 0x80;
}

size_t CharacterBoundary(const String& text, size_t byteCount) noexcept {
    if (byteCount > text.Length()) {
        byteCount = text.Length();
    }
    while (byteCount > 0 && CutInsideCharacter(text, byteCount)) {
        --byteCount;
    }
    return byteCount;
}

// Cuts at a character boundary and marks the cut.
String CutLine(const String& text) {
    if (text.Length() <= maximumLineBytes) {
        return text;
    }
    String result = text.Substring(0, CharacterBoundary(text, maximumLineBytes));
    result.Append(" ...");
    return result;
}

bool HasTime(const String& line) noexcept {
    return line.Length() >= 23 && IsDigit(line[0]) && line[4] == '-' && line[7] == '-' && line[10] == ' '
        && line[13] == ':' && line[16] == ':' && line[19] == '.';
}

// A scoped query must not return another process's records, even when hilog
// accepts the filter but returns unfiltered output.
bool MatchesProcessBatch(const String& line, const Array<int64_t>& ids, size_t offset) {
    if (ids.IsEmpty()) {
        return true;
    }
    size_t pos = 23;
    while (pos < line.Length() && IsDigit(line[pos])) {
        ++pos;
    }
    if (pos >= line.Length() || (line[pos] != ' ' && line[pos] != '\t')) {
        return false;
    }
    while (pos < line.Length() && (line[pos] == ' ' || line[pos] == '\t')) {
        ++pos;
    }
    const size_t start = pos;
    while (pos < line.Length() && IsDigit(line[pos])) {
        ++pos;
    }
    int64_t pid = 0;
    if (pos >= line.Length() || (line[pos] != ' ' && line[pos] != '\t') ||
        !line.Substring(start, pos - start).ParseInteger(pid)) {
        return false;
    }
    for (size_t i = offset; i < ids.Count() && i - offset < maximumProcessIds; ++i) {
        if (ids[i] == pid) {
            return true;
        }
    }
    return false;
}

const char* LevelLetters(const String& level, int& minimumIndex) noexcept {
    for (size_t i = 0; i < levelCount; ++i) {
        if (level.Equals(levelNames[i], strlen(levelNames[i]))) {
            minimumIndex = static_cast<int>(i);
            return levelNames[i];
        }
    }
    return nullptr;
}

bool IsCrashFileNameCharacter(char character) noexcept {
    return IsLetter(character) || IsDigit(character) || character == '.' || character == '_' || character == '-'
        || character == ':';
}

bool StartsWithAny(const String& line, const Array<String>& prefixes) noexcept {
    for (size_t i = 0; i < prefixes.Count(); ++i) {
        if (line.StartsWith(prefixes[i])) {
            return true;
        }
    }
    return false;
}

bool IsDigits(const String& text) noexcept {
    if (text.IsEmpty()) {
        return false;
    }
    for (size_t i = 0; i < text.Length(); ++i) {
        if (!IsDigit(text[i])) {
            return false;
        }
    }
    return true;
}

String TextAfterLabel(const String& line, const char* label) {
    return line.Substring(strlen(label)).Trim();
}

}  // namespace

bool ParseCrashName(const String& fileName, CrashEntry& entry) {
    if (!fileName.EndsWith(String(".log"))) {
        return false;
    }
    const String stem = fileName.Substring(0, fileName.Length() - 4);
    const size_t timeSeparator = stem.LastIndexOf('-');
    if (timeSeparator == String::notFound) {
        return false;
    }
    const String timeText = stem.Substring(timeSeparator + 1);
    if (timeText.Length() < 14 || !IsDigits(timeText)) {
        return false;
    }
    const String beforeTime = stem.Substring(0, timeSeparator);
    const size_t identifierSeparator = beforeTime.LastIndexOf('-');
    if (identifierSeparator == String::notFound) {
        return false;
    }
    const String identifierText = beforeTime.Substring(identifierSeparator + 1);
    if (!IsDigits(identifierText)) {
        return false;
    }
    const String beforeIdentifier = beforeTime.Substring(0, identifierSeparator);
    const size_t kindSeparator = beforeIdentifier.IndexOf(String("-"));
    if (kindSeparator == String::notFound) {
        return false;
    }
    const String processName = beforeIdentifier.Substring(kindSeparator + 1);
    if (kindSeparator == 0 || processName.IsEmpty()) {
        return false;
    }
    String time;
    time.Append(timeText.Substring(0, 4));
    time.Append("-");
    time.Append(timeText.Substring(4, 2));
    time.Append("-");
    time.Append(timeText.Substring(6, 2));
    time.Append(" ");
    time.Append(timeText.Substring(8, 2));
    time.Append(":");
    time.Append(timeText.Substring(10, 2));
    time.Append(":");
    time.Append(timeText.Substring(12, 2));
    entry.fileName = fileName;
    entry.kind = beforeIdentifier.Substring(0, kindSeparator);
    entry.processName = processName;
    entry.time = time;
    return true;
}

bool CrashMatchesApp(const CrashEntry& entry, const String& app) {
    return app.IsEmpty() || entry.processName == app || entry.processName.StartsWith(app + ":");
}

CrashReport ParseCrashText(const String& text, size_t maximumBytes) {
    CrashReport report;
    const size_t contentBytes = CharacterBoundary(text, maximumBytes);
    report.content = text.Substring(0, contentBytes);
    report.isCut = contentBytes < text.Length();

    const Array<String> lines = report.content.SplitLines();
    bool hasReason = false;
    String errorName;
    String errorMessage;
    bool hasErrorMessage = false;
    Array<String> stackPrefixes;
    stackPrefixes.Push(String("Stacktrace:"));
    stackPrefixes.Push(String("Fault thread info:"));
    Array<String> stackEnds;
    stackEnds.Push(String("Registers:"));
    stackEnds.Push(String("Other thread info:"));
    stackEnds.Push(String("HiLog:"));
    bool inStack = false;
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (inStack) {
            if (line.IsEmpty() || StartsWithAny(line, stackEnds) || report.stack.Count() >= maximumStackLines) {
                inStack = false;
            } else {
                report.stack.Push(line);
                continue;
            }
        }
        if (StartsWithAny(line, stackPrefixes)) {
            inStack = true;
            continue;
        }
        if (line.StartsWith(String("Reason:"))) {
            if (!hasReason) {
                report.reason = TextAfterLabel(line, "Reason:");
                hasReason = true;
            }
        } else if (line.StartsWith(String("Error name:"))) {
            if (errorName.IsEmpty()) {
                errorName = TextAfterLabel(line, "Error name:");
            }
        } else if (line.StartsWith(String("Error message:"))) {
            if (!hasErrorMessage) {
                errorMessage = TextAfterLabel(line, "Error message:");
                hasErrorMessage = true;
            }
        }
    }
    if (!errorName.IsEmpty() && !errorMessage.IsEmpty()) {
        report.message = errorName + String(": ") + errorMessage;
    } else if (!errorName.IsEmpty()) {
        report.message = errorName;
    } else if (!errorMessage.IsEmpty()) {
        report.message = errorMessage;
    }
    return report;
}

DeviceLog::DeviceLog(const HdcClient& hdcClient, const String& deviceSerial) : client(hdcClient), serial(deviceSerial) {
}

bool DeviceLog::Read(const LogQuery& query, LogAnswer& answer, String& problem) const {
    answer = LogAnswer();
    problem.Clear();
    // hilog accepts at most five PIDs. Keep one cutoff and one global limit across all batches.
    String startTime;
    LogAnswer combined;
    for (size_t offset = 0; offset == 0 || offset < query.processIds.Count(); offset += maximumProcessIds) {
        LogAnswer batch;
        if (!ReadBatch(query, offset, startTime, batch, problem)) {
            return false;
        }
        if (offset == 0) {
            combined = Move(batch);
            continue;
        }
        combined.matchCount += batch.matchCount;
        combined.linesCut = combined.linesCut || batch.linesCut;
        // Merge the two chronological tails. Each timestamp has 23 sortable characters.
        Array<String> merged;
        size_t left = 0;
        size_t right = 0;
        const size_t total = combined.lines.Count() + batch.lines.Count();
        for (size_t i = 0; i < total; ++i) {
            const bool takeLeft = right == batch.lines.Count() || (left < combined.lines.Count() &&
                strncmp(combined.lines[left].Data(), batch.lines[right].Data(), 23) <= 0);
            String& line = takeLeft ? combined.lines[left++] : batch.lines[right++];
            if (total - i <= query.limit) {
                merged.Push(Move(line));
            }
        }
        combined.lines = Move(merged);
    }
    answer = Move(combined);
    return true;
}

bool DeviceLog::ReadBatch(const LogQuery& query, size_t offset, String& startTime, LogAnswer& answer, String& problem) const {
    int minimumIndex = 0;
    if (LevelLetters(query.minimumLevel, minimumIndex) == nullptr) {
        problem = String("Unknown level: ") + query.minimumLevel;
        return false;
    }
    String command;
    const bool readClock = query.sinceSeconds > 0 && offset == 0;
    if (readClock) {
        command.Append("date -d @$(( $(date +%s) - ");
        command.Append(String::FromInteger(query.sinceSeconds));
        command.Append(" )) '+%Y-%m-%d %H:%M:%S'; ");
    }
    command.Append("hilog -x -v year");
    if (minimumIndex > 0) {
        command.Append(" -L ");
        bool firstLetter = true;
        for (size_t i = static_cast<size_t>(minimumIndex); i < levelCount; ++i) {
            if (!firstLetter) {
                command.Append(",");
            }
            command.Append(levelLetters[i]);
            firstLetter = false;
        }
    }
    if (query.applicationOnly) {
        command.Append(" -t app");
    }
    if (!query.processIds.IsEmpty()) {
        command.Append(" -P ");
        for (size_t i = offset; i < query.processIds.Count() && i - offset < maximumProcessIds; ++i) {
            if (i > offset) {
                command.Append(",");
            }
            command.Append(String::FromInteger(query.processIds[i]));
        }
    }
    if (!query.tag.IsEmpty()) {
        command.Append(" -T ");
        command.Append(QuoteShellArgument(query.tag));
    }
    const HdcOutcome outcome = client.ShellWithStatus(serial, command, 30000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (outcome.shellExitCode != 0) {
        problem = "Cannot confirm successful hilog execution.";
        return false;
    }

    answer.lines.Clear();
    answer.matchCount = 0;
    const Array<String> lines = outcome.output.SplitLines();
    size_t firstLine = 0;
    if (readClock) {
        startTime = lines.IsEmpty() ? String() : lines[0].Trim();
        if (startTime.Length() != 19) {
            problem = String("The clock of the device could not be read: ") + startTime;
            return false;
        }
        firstLine = 1;
    }
    bool rawHasTime = false;
    for (size_t i = firstLine; i < lines.Count(); ++i) {
        if (HasTime(lines[i])) {
            rawHasTime = true;
            break;
        }
    }
    const String needle = query.containedText.ToLower();
    String entry;
    bool hasEntry = false;
    Array<String> keptEntries;
    auto keepEntry = [&](const String& text) {
        if (query.sinceSeconds > 0 && strcmp(text.Substring(0, 19).Data(), startTime.Data()) < 0) {
            return;
        }
        if (!needle.IsEmpty() && !text.ToLower().Contains(needle)) {
            return;
        }
        answer.linesCut = answer.linesCut || text.Length() > maximumLineBytes;
        keptEntries.Push(CutLine(text));
    };
    for (size_t i = firstLine; i < lines.Count(); ++i) {
        const String& line = lines[i];
        if (HasTime(line)) {
            if (!MatchesProcessBatch(line, query.processIds, offset)) {
                problem = "Cannot confirm the requested process for every hilog entry.";
                return false;
            }
            if (hasEntry) {
                keepEntry(entry);
            }
            entry = line;
        } else if (hasEntry) {
            entry.Append("\n");
            entry.Append(line);
        } else {
            continue;
        }
        hasEntry = true;
    }
    if (hasEntry) {
        keepEntry(entry);
    }
    answer.matchCount = keptEntries.Count();
    const size_t firstKept = keptEntries.Count() > query.limit ? keptEntries.Count() - query.limit : 0;
    for (size_t i = firstKept; i < keptEntries.Count(); ++i) {
        answer.lines.Push(keptEntries[i]);
    }
    if (!rawHasTime) {
        String text;
        for (size_t i = firstLine; i < lines.Count(); ++i) {
            if (!text.IsEmpty()) {
                text.Append("\n");
            }
            text.Append(lines[i]);
        }
        text = text.Trim();
        if (!text.IsEmpty() && (text.Contains(String("[CODE:")) || text.StartsWith(String("Invalid")))) {
            problem = String("hilog: ") + text;
            return false;
        }
    }
    return true;
}

bool DeviceLog::ListCrashes(const String& processName, Array<CrashEntry>& entries, String& problem) const {
    const HdcOutcome outcome = client.ShellWithStatus(serial, String("ls -t ") + String(crashDirectory), 15000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (outcome.shellExitCode != 0) {
        problem = "Cannot confirm successful listing of device crash files.";
        return false;
    }
    const String trimmed = outcome.output.Trim();
    if (trimmed.Contains(String("Permission denied")) || trimmed.Contains(String("No such file"))) {
        problem = String("The crash files of the device cannot be read: ") + trimmed;
        return false;
    }
    entries.Clear();
    const Array<String> lines = outcome.output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (line.IsEmpty()) {
            continue;
        }
        CrashEntry entry;
        if (!ParseCrashName(line, entry)) {
            continue;
        }
        if (!CrashMatchesApp(entry, processName)) {
            continue;
        }
        entries.Push(Move(entry));
    }
    return true;
}

bool DeviceLog::ReadCrash(const String& fileName, size_t maximumBytes, CrashReport& report, String& problem) const {
    report = CrashReport();
    problem.Clear();
    CrashEntry entry;
    bool isValidName = ParseCrashName(fileName, entry) && fileName.Length() <= crashFileNameLimit;
    for (size_t i = 0; i < fileName.Length() && isValidName; ++i) {
        if (!IsCrashFileNameCharacter(fileName[i])) {
            isValidName = false;
        }
    }
    if (!isValidName) {
        problem = String("This is not the name of a crash file: ") + fileName;
        return false;
    }
    // One byte of lookahead distinguishes an exact fit from a truncated UTF-8 sequence.
    const size_t limit = maximumBytes < maximumCrashFileBytes ? maximumBytes : maximumCrashFileBytes;
    const String command = String::Format("head -c %zu ", limit + 1) + QuoteShellArgument(String(crashDirectory) + String("/") + fileName);
    const HdcOutcome outcome = client.ShellWithStatus(serial, command, 30000);
    if (!outcome.succeeded) {
        problem = outcome.problem;
        return false;
    }
    if (outcome.shellExitCode != 0) {
        problem = outcome.shellExitCode < 0 ? String("Could not verify the crash file read: ") + fileName
            : String("Could not read the crash file: ") + fileName + " (exit " + String::FromInteger(outcome.shellExitCode) + ").";
        return false;
    }
    report = ParseCrashText(outcome.output.Replace(String("\r\n"), String("\n")), limit);
    return true;
}

}  // namespace HarmonyMcp
