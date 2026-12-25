#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct TestCaseResult {
    String suite;
    String name;
    String outcome;                     // "passed", "failed", "error", "ignored" or "unfinished"
    String message;
    Array<String> stack;                // trimmed lines without "at "
    int64_t durationMilliseconds = -1;  // -1: unknown
};

struct TestReport {
    Array<TestCaseResult> cases;
    int64_t passedCount = 0;
    int64_t failedCount = 0;            // failed, error and unfinished
    int64_t ignoredCount = 0;
    bool finished = false;              // the summary line was found
    String problem;                     // reason of the test program when the run as a whole failed, may be empty
};

TestReport ParseLocalTestReport(const String& text);     // file test_result.txt of "hvigorw test"
TestReport ParseDeviceTestReport(const String& output);  // output of "aa test"
// Members total, passed, failed, ignored, failures (array) and, when includePassed is true, passedCases (array of "Suite#case").
JsonValue TestReportToJson(const TestReport& report, bool includePassed);

}  // namespace HarmonyMcp
