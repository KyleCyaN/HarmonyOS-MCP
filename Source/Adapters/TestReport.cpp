#include "Adapters/TestReport.h"

#include "Adapters/AppClient.h"

namespace HarmonyMcp {

namespace {

const size_t stackLimit = 12;
const size_t messageLimit = 2000;

// True when line starts with prefix; rest receives the trimmed text behind it.
bool TakeRest(const String& line, const char* prefix, String& rest) {
    const String prefixText(prefix);
    if (!line.StartsWith(prefixText)) {
        return false;
    }
    rest = line.Substring(prefixText.Length()).Trim();
    return true;
}

String StackLine(const String& line) {
    const String trimmed = line.Trim();
    if (trimmed.StartsWith(String("at "))) {
        return trimmed.Substring(3);
    }
    return trimmed;
}

String CleanMessage(const String& message, const String& caseName) {
    const String trimmed = message.Trim();
    const String prefix = String("Error in ") + caseName + String(", ");
    if (trimmed.StartsWith(prefix)) {
        return trimmed.Substring(prefix.Length()).Trim();
    }
    return trimmed;
}

bool IsFailedOutcome(const String& outcome) {
    return outcome == "failed" || outcome == "error" || outcome == "unfinished";
}

bool EndsWithHookError(const String& line) {
    return line.EndsWith(", error in beforeAll function") || line.EndsWith(", error in afterAll function");
}

// Immediately after suiteconsuming, the first line of a hook message can
// look exactly like a legitimate class or worker declaration. Hypium puts
// the distinguishing suffix on the last line of the message.
bool HookContinues(const Array<String>& lines, size_t start) {
    for (size_t i = start; i < lines.Count(); ++i) {
        const String text = lines[i].Trim();
        if (text.StartsWith("OHOS_REPORT_") || text.StartsWith("TestFinished-")) {
            break;
        }
        if (EndsWithHookError(text)) {
            return true;
        }
    }
    return false;
}

void CountCases(TestReport& report) {
    report.passedCount = 0;
    report.failedCount = 0;
    report.ignoredCount = 0;
    for (size_t i = 0; i < report.cases.Count(); ++i) {
        const String& outcome = report.cases[i].outcome;
        if (outcome == "passed") {
            ++report.passedCount;
        } else if (outcome == "ignored") {
            ++report.ignoredCount;
        } else if (IsFailedOutcome(outcome)) {
            ++report.failedCount;
        }
    }
}

// Cuts a message to messageLimit bytes without splitting a UTF-8 character.
String CutMessage(const String& message) {
    if (message.Length() <= messageLimit) {
        return message;
    }
    size_t cutLength = messageLimit;
    while (cutLength > 0) {
        const unsigned char value = static_cast<unsigned char>(message[cutLength]);
        if ((value & 0xC0) != 0x80) {
            break;
        }
        --cutLength;
    }
    return message.Substring(0, cutLength);
}

String ResultOutcome(const String& result) {
    if (result == "Success") {
        return String("passed");
    }
    if (result == "Failure") {
        return String("failed");
    }
    if (result == "Error") {
        return String("error");
    }
    const String lowered = result.ToLower();
    if (lowered.StartsWith(String("ignore")) || lowered.StartsWith(String("skip"))) {
        return String("ignored");
    }
    return String("error");
}

String CodeOutcome(int64_t outcomeCode) {
    if (outcomeCode == 0) {
        return String("passed");
    }
    if (outcomeCode == -2) {
        return String("failed");
    }
    if (outcomeCode == -3 || outcomeCode == -4) {
        return String("ignored");
    }
    return String("error");
}

bool MatchesSummary(const String& summary, const TestReport& report, bool requireAll = false) {
    const Array<String> counts = summary.Split(',');
    int64_t errors = 0;
    for (const auto& item : report.cases) {
        if (item.outcome == "error") {
            ++errors;
        }
    }
    struct Counter {
        const char* label;
        int64_t expected;
        bool found = false;
    };
    Counter fields[] = {
        {"Tests run:", static_cast<int64_t>(report.cases.Count())},
        {"Pass:", report.passedCount},
        {"Failure:", report.failedCount - errors},
        {"Error:", errors},
        {"Ignore:", report.ignoredCount}
    };
    for (const auto& item : counts) {
        const String field = item.Trim();
        for (auto& counter : fields) {
            String value;
            if (TakeRest(field, counter.label, value)) {
                int64_t actual = 0;
                if (counter.found || !value.ParseInteger(actual) || actual != counter.expected) {
                    return false;
                }
                counter.found = true;
                break;
            }
        }
    }
    // Device runners emit all five fields, sometimes followed by extra data such as SkipSpec.
    if (requireAll) {
        for (const auto& counter : fields) {
            if (!counter.found) {
                return false;
            }
        }
    }
    return fields[0].found;
}

}  // namespace

TestReport ParseLocalTestReport(const String& text) {
    TestReport report;
    const Array<String> lines = text.SplitLines();
    String suite;
    TestCaseResult current;
    String summary;
    bool isOpen = false;
    size_t labelBytes = 0;
    String message;

    for (size_t i = 0; i < lines.Count(); ++i) {
        const String& line = lines[i];
        if (line.StartsWith(String("class="))) {
            suite = line.Substring(6);
            if (suite.Length() > 4096 || report.finished) {
                report.problem = "Invalid or oversized suite in the test report.";
                return report;
            }
            continue;
        }
        if (line.StartsWith(String("test="))) {
            labelBytes += suite.Length() + line.Length();
            if (report.finished || line.Length() <= 5 || line.Length() > 4101 || labelBytes > 4 * 1024 * 1024 ||
                report.cases.Count() >= 50000) {
                report.problem = "Unexpected or oversized test case list.";
                return report;
            }
            if (isOpen) {
                current.outcome = String("unfinished");
                current.message = CleanMessage(message, current.name);
                report.cases.Push(current);
            }
            current = TestCaseResult();
            current.suite = suite;
            current.name = line.Substring(5);
            message.Clear();
            isOpen = true;
            continue;
        }
        if (line.StartsWith(String("result="))) {
            if (!isOpen) {
                report.problem = "Test result without an open case.";
                return report;
            }
            current.outcome = ResultOutcome(line.Substring(7));
            current.message = CleanMessage(message, current.name);
            report.cases.Push(current);
            isOpen = false;
            continue;
        }
        if (line.StartsWith(String("Tests run:"))) {
            if (isOpen) {
                report.problem = "The local test summary arrived before the last case finished.";
                return report;
            }
            if (report.finished) {
                report.problem = "Multiple summaries were found in the test report.";
            }
            summary = line;
            report.finished = true;
            continue;
        }
        if (isOpen) {
            const String trimmed = line.Trim();
            if (trimmed.StartsWith(String("at ")) && line.Length() > 0 && line[0] == ' ') {
                if (current.stack.Count() < stackLimit) {
                    current.stack.Push(StackLine(line));
                }
                continue;
            }
            if (!trimmed.IsEmpty()) {
                if (!message.IsEmpty()) {
                    message.AppendCharacter('\n');
                }
                message.Append(trimmed);
            }
        }
    }

    if (isOpen) {
        current.outcome = String("unfinished");
        current.message = CleanMessage(message, current.name);
        report.cases.Push(current);
    }
    CountCases(report);
    if (report.finished && !MatchesSummary(summary, report)) {
        report.problem = "The test summary does not match the recorded cases.";
    }
    return report;
}

TestReport ParseDeviceTestReport(const String& output) {
    TestReport report;
    const Array<String> lines = output.SplitLines();
    String suite;
    String name;
    String message;
    Array<String> pendingStack;
    String key;
    bool isOpen = false;
    bool hasTestField = false;
    size_t labelBytes = 0;
    int64_t resultCode = 0;
    bool hasResultCode = false;
    int64_t reportCode = 0;
    bool hasReportCode = false;
    String summary;
    String resultMessage;

    for (size_t i = 0; i < lines.Count(); ++i) {
        const String& line = lines[i];
        String rest;
        if (TakeRest(line, "OHOS_REPORT_STATUS_CODE:", rest)) {
            int64_t statusCode = 0;
            if (!rest.ParseInteger(statusCode) || report.finished || (statusCode == 1) == isOpen ||
                name.IsEmpty() || (isOpen && (name != report.cases.Last().name || suite != report.cases.Last().suite))) {
                report.problem = "The device test case records are incomplete or out of order.";
                continue;
            }
            if (statusCode == 1) {
                labelBytes += name.Length() + suite.Length();
                if (name.Length() > 4096 || suite.Length() > 4096 || labelBytes > 4 * 1024 * 1024 ||
                    report.cases.Count() >= 50000) {
                    report.problem = "The device test case list exceeds the report limit.";
                    return report;
                }
                TestCaseResult caseResult;
                caseResult.suite = suite;
                caseResult.name = name;
                caseResult.outcome = String("unfinished");
                report.cases.Push(caseResult);
                isOpen = true;
            } else {
                TestCaseResult& lastCase = report.cases.Last();
                lastCase.outcome = CodeOutcome(statusCode);
                if (lastCase.outcome == "failed" || lastCase.outcome == "error") {
                    lastCase.message = CleanMessage(message, name);
                    lastCase.stack = pendingStack;
                }
                isOpen = false;
                name.Clear();
            }
            hasTestField = false;
            message.Clear();
            pendingStack.Clear();
            key.Clear();
            continue;
        }
        if (line.StartsWith(String("OHOS_REPORT_STATUS:"))) {
            String field = line.Substring(19);
            if (field.StartsWith(String(" "))) {
                field = field.Substring(1);
            }
            // Hypium's suiteDone prints a bare hook error after suiteconsuming,
            // even when every case passed and both final codes are zero. The
            // message may itself contain '=' or have several lines.
            const String shortMessage("shortMsg=");
            const bool suiteEnd = key == "suiteconsuming";
            const bool hook = ((suiteEnd || !field.Contains("=")) && EndsWithHookError(field)) ||
                (suiteEnd && HookContinues(lines, i + 1));
            if (field.StartsWith(shortMessage) || hook ||
                (suiteEnd && !field.StartsWith("currentWorkerName=") && !field.StartsWith("class="))) {
                const String detail = field.StartsWith(shortMessage) ? field.Substring(shortMessage.Length()) : field;
                report.problem = CutMessage(String("Device test suite ") + suite + " failed: " + detail);
                key = "suiteError";
                continue;
            }
            const size_t separator = field.IndexOf(String("="));
            if (separator == String::notFound) {
                continue;
            }
            const String fieldKey = field.Substring(0, separator);
            const String value = field.Substring(separator + 1);
            if (fieldKey == "class") {
                suite = value;
            } else if (fieldKey == "test") {
                if (hasTestField || value.IsEmpty() || report.finished || hasResultCode) {
                    report.problem = "Unexpected or duplicate device test name.";
                    return report;
                }
                hasTestField = true;
                name = value;
            } else if (fieldKey == "stream") {
                message = value;
            } else if (fieldKey == "stack") {
                pendingStack.Clear();
                const String stackText = StackLine(value);
                if (!stackText.IsEmpty()) {
                    pendingStack.Push(stackText);
                }
            } else if (fieldKey == "consuming") {
                if (!report.cases.IsEmpty() && !isOpen) {
                    int64_t duration = 0;
                    if (value.ParseInteger(duration)) {
                        report.cases.Last().durationMilliseconds = duration;
                    }
                }
            }
            key = fieldKey;
            continue;
        }
        if (TakeRest(line, "OHOS_REPORT_RESULT:", rest)) {
            if (rest.StartsWith("stream=Tests run:")) {
                if (report.finished || hasResultCode || isOpen || !name.IsEmpty()) {
                    report.problem = "Unexpected or duplicate device test summary.";
                }
                summary = rest.Substring(String("stream=").Length());
                report.finished = true;
            }
            key.Clear();
            continue;
        }
        if (TakeRest(line, "OHOS_REPORT_CODE:", rest)) {
            if (hasReportCode || !rest.ParseInteger(reportCode)) {
                report.problem = "Invalid or duplicate device test report code.";
            }
            hasReportCode = true;
            key.Clear();
            continue;
        }
        if (line.StartsWith(String("OHOS_REPORT_"))) {
            key.Clear();
            continue;
        }
        if (TakeRest(line, "TestFinished-ResultCode:", rest)) {
            if (hasResultCode || !rest.ParseInteger(resultCode)) {
                report.problem = "Invalid or duplicate device test runner result.";
            }
            hasResultCode = true;
            key.Clear();
            continue;
        }
        if (TakeRest(line, "TestFinished-ResultMsg:", rest)) {
            resultMessage = rest;
            key.Clear();
            continue;
        }
        const String trimmed = line.Trim();
        if (trimmed.IsEmpty()) {
            continue;
        }
        if (key == "stack") {
            if (pendingStack.Count() < stackLimit) {
                pendingStack.Push(StackLine(line));
            }
        } else if (key == "stream") {
            message.AppendCharacter('\n');
            message.Append(line);
        } else if (key == "suiteError" && report.problem.Length() < messageLimit) {
            report.problem = CutMessage(report.problem + "\n" + trimmed);
        }
    }

    CountCases(report);
    if (resultCode != 0) {
        report.problem = resultMessage.IsEmpty() ? String("Device test runner failed with code ") + String::FromInteger(resultCode) : resultMessage;
    } else if (report.problem.IsEmpty()) {
        if (!report.finished) {
            report.problem = DescribeDeviceError(output);
        } else if (!hasResultCode) {
            report.problem = "The device test runner did not return a final result.";
        } else if (!MatchesSummary(summary, report, true) || (reportCode != 0 && report.failedCount == 0)) {
            report.problem = "The device test summary does not match the recorded cases.";
        }
    }
    return report;
}

JsonValue TestReportToJson(const TestReport& report, bool includePassed) {
    JsonValue failures = JsonValue::NewArray();
    JsonValue passedCases = JsonValue::NewArray();
    for (size_t i = 0; i < report.cases.Count(); ++i) {
        const TestCaseResult& caseResult = report.cases[i];
        if (caseResult.outcome == "passed") {
            if (includePassed) {
                passedCases.Push(JsonValue::FromText(caseResult.suite + String("#") + caseResult.name));
            }
            continue;
        }
        if (!IsFailedOutcome(caseResult.outcome)) {
            continue;
        }
        JsonValue item = JsonValue::NewObject();
        item.SetText(String("suite"), caseResult.suite);
        item.SetText(String("case"), caseResult.name);
        item.SetText(String("outcome"), caseResult.outcome);
        if (!caseResult.message.IsEmpty()) {
            item.SetText(String("message"), CutMessage(caseResult.message));
        }
        if (!caseResult.stack.IsEmpty()) {
            JsonValue stackArray = JsonValue::NewArray();
            for (size_t j = 0; j < caseResult.stack.Count(); ++j) {
                stackArray.Push(JsonValue::FromText(caseResult.stack[j]));
            }
            item.Set(String("stack"), stackArray);
        }
        if (caseResult.durationMilliseconds >= 0) {
            item.SetInteger(String("durationMilliseconds"), caseResult.durationMilliseconds);
        }
        failures.Push(item);
    }

    JsonValue json = JsonValue::NewObject();
    json.SetInteger(String("total"), static_cast<int64_t>(report.cases.Count()));
    json.SetInteger(String("passed"), report.passedCount);
    json.SetInteger(String("failed"), report.failedCount);
    json.SetInteger(String("ignored"), report.ignoredCount);
    json.Set(String("failures"), failures);
    if (includePassed) {
        json.Set(String("passedCases"), passedCases);
    }
    return json;
}

}  // namespace HarmonyMcp
