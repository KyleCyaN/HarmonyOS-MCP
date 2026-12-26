#include "TestFramework.h"

#include "Core/SystemLock.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>

namespace HarmonyMcp {
namespace Testing {

namespace {

TestRegistration* registrationHead = nullptr;
TestRegistration* registrationTail = nullptr;
int failureCount = 0;

int TextContains(const char* text, const char* part) {
    if (part == nullptr || part[0] == '\0') {
        return 1;
    }
    return strstr(text, part) != nullptr ? 1 : 0;
}

}  // namespace

TestRegistration::TestRegistration(const char* testName, TestFunction testFunction)
    : name(testName),
      function(testFunction),
      next(nullptr) {
    if (registrationHead == nullptr) {
        registrationHead = this;
        registrationTail = this;
    } else {
        registrationTail->next = this;
        registrationTail = this;
    }
}

void ReportFailure(const char* filePath, int lineNumber, const char* message) {
    printf("    FAILED %s(%d): %s\n", filePath, lineNumber, message);
    failureCount++;
}

bool CheckIntegerEqual(long long actual, long long expected, const char* expressionText, const char* filePath, int lineNumber) {
    if (actual == expected) {
        return true;
    }
    char messageText[1024];
    snprintf(messageText, sizeof(messageText), "%s: expected %lld, actual %lld", expressionText, expected, actual);
    ReportFailure(filePath, lineNumber, messageText);
    return false;
}

bool CheckTextEqual(const char* actual, const char* expected, const char* expressionText, const char* filePath, int lineNumber) {
    const char* actualText = (actual != nullptr) ? actual : "(null)";
    const char* expectedText = (expected != nullptr) ? expected : "(null)";
    if (strcmp(actualText, expectedText) == 0) {
        return true;
    }
    char messageText[4096];
    snprintf(messageText, sizeof(messageText), "%s: expected \"%s\", actual \"%s\"", expressionText, expectedText, actualText);
    ReportFailure(filePath, lineNumber, messageText);
    return false;
}

int RunAllTests(const char* nameFilter) {
    int runCount = 0;
    int failedCount = 0;
    for (TestRegistration* registration = registrationHead; registration != nullptr; registration = registration->next) {
        if (nameFilter != nullptr && !TextContains(registration->name, nameFilter)) {
            continue;
        }
        fflush(stdout);
        int failureBefore = failureCount;
        registration->function();
        int failureAfter = failureCount;
        fflush(stdout);
        runCount++;
        if (failureAfter == failureBefore) {
            printf("[ OK ] %s\n", registration->name);
        } else {
            failedCount++;
            printf("[FAIL] %s\n", registration->name);
        }
    }
    printf("%d test(s), %d failed\n", runCount, failedCount);
    fflush(stdout);
    if (runCount > 0 && failedCount == 0) {
        return 0;
    }
    return 1;
}

}  // namespace Testing
}  // namespace HarmonyMcp

int main(int argumentCount, char** argumentValues) {
    SetConsoleOutputCP(CP_UTF8);
    // The fake devices and emulators use the same named locks across builds.
    // Keep independent test executables from reserving one another's fixtures.
    HarmonyMcp::SystemLock suiteLock(HarmonyMcp::String("HarmonyMcp.UnitTests"));
    if (suiteLock.Lock(300000, nullptr) != HarmonyMcp::LockOutcome::Locked) {
        fprintf(stderr, "Cannot reserve the shared test devices for this run.\n");
        return 1;
    }
    const char* nameFilter = nullptr;
    if (argumentCount > 1) {
        nameFilter = argumentValues[1];
    }
    return HarmonyMcp::Testing::RunAllTests(nameFilter);
}
