#pragma once

namespace HarmonyMcp {
namespace Testing {

using TestFunction = void (*)();

class TestRegistration {
public:
    TestRegistration(const char* testName, TestFunction testFunction);
    const char* name;
    TestFunction function;
    TestRegistration* next;
};

void ReportFailure(const char* filePath, int lineNumber, const char* message);
bool CheckIntegerEqual(long long actual, long long expected, const char* expressionText, const char* filePath, int lineNumber);
bool CheckTextEqual(const char* actual, const char* expected, const char* expressionText, const char* filePath, int lineNumber);
int RunAllTests(const char* nameFilter);

}  // namespace Testing
}  // namespace HarmonyMcp

#define TEST_CASE(testName)                                                          \
    static void testName();                                                          \
    static ::HarmonyMcp::Testing::TestRegistration registration##testName(#testName, testName); \
    static void testName()

#define CHECK(condition)                                                             \
    do {                                                                             \
        if (!(condition)) {                                                          \
            ::HarmonyMcp::Testing::ReportFailure(__FILE__, __LINE__, #condition);    \
        }                                                                            \
    } while (false)

#define REQUIRE(condition)                                                           \
    do {                                                                             \
        if (!(condition)) {                                                          \
            ::HarmonyMcp::Testing::ReportFailure(__FILE__, __LINE__, #condition);    \
            return;                                                                  \
        }                                                                            \
    } while (false)

#define CHECK_INTEGER(actual, expected)                                              \
    (void)::HarmonyMcp::Testing::CheckIntegerEqual(                                  \
        static_cast<long long>(actual),                                              \
        static_cast<long long>(expected),                                            \
        #actual,                                                                     \
        __FILE__,                                                                    \
        __LINE__)

#define CHECK_TEXT(actual, expected)                                                 \
    (void)::HarmonyMcp::Testing::CheckTextEqual(                                     \
        (actual),                                                                    \
        (expected),                                                                  \
        #actual,                                                                     \
        __FILE__,                                                                    \
        __LINE__)
