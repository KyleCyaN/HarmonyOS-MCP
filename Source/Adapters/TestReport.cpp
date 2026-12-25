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

}  // namespace

TestReport ParseLocalTestReport(const String& text) {
    TestReport report;
    const Array<String> lines = text.SplitLines();
    String suite;
    TestCaseResult current;
    bool isOpen = false;
    String message;

    for (size_t i = 0; i < lines.Count(); ++i) {
        const String& line = lines[i];
        if (line.StartsWith(String("class="))) {
            suite = line.Substring(6);
            continue;
        }
        if (line.StartsWith(String("test="))) {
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
        if (isOpen && line.StartsWith(String("result="))) {
            current.outcome = ResultOutcome(line.Substring(7));
            current.message = CleanMessage(message, current.name);
            report.cases.Push(current);
            isOpen = false;
            continue;
        }
        if (line.StartsWith(String("Tests run:"))) {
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
    int64_t resultCode = 0;
    String resultMessage;

    for (size_t i = 0; i < lines.Count(); ++i) {
        const String& line = lines[i];
        String rest;
        if (TakeRest(line, "OHOS_REPORT_STATUS_CODE:", rest)) {
            int64_t statusCode = 0;
            if (!rest.ParseInteger(statusCode)) {
                continue;
            }
            if (statusCode == 1) {
                TestCaseResult caseResult;
                caseResult.suite = suite;
                caseResult.name = name;
                caseResult.outcome = String("unfinished");
                report.cases.Push(caseResult);
                isOpen = true;
            } else if (isOpen) {
                TestCaseResult& lastCase = report.cases.Last();
                lastCase.outcome = CodeOutcome(statusCode);
                if (lastCase.outcome == "failed" || lastCase.outcome == "error") {
                    lastCase.message = CleanMessage(message, name);
                    lastCase.stack = pendingStack;
                }
                isOpen = false;
            }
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
            const size_t separator = field.IndexOf(String("="));
            if (separator == String::notFound) {
                continue;
            }
            const String fieldKey = field.Substring(0, separator);
            const String value = field.Substring(separator + 1);
            if (fieldKey == "class") {
                suite = value;
            } else if (fieldKey == "test") {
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
        if (line.StartsWith(String("OHOS_REPORT_RESULT:"))) {
            if (line.Contains(String("Tests run:"))) {
                report.finished = true;
            }
            key.Clear();
            continue;
        }
        if (line.StartsWith(String("OHOS_REPORT_"))) {
            key.Clear();
            continue;
        }
        if (TakeRest(line, "TestFinished-ResultCode:", rest)) {
            int64_t finishedCode = 0;
            if (rest.ParseInteger(finishedCode)) {
                resultCode = finishedCode;
            }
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
        }
    }

    if (resultCode != 0 && !resultMessage.IsEmpty()) {
        report.problem = resultMessage;
    }
    if (report.problem.IsEmpty() && !report.finished) {
        report.problem = DescribeDeviceError(output);
    }
    CountCases(report);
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
