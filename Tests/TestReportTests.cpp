#include "TestFramework.h"

#include "Adapters/TestReport.h"

namespace HarmonyMcp {

namespace {

const char* const localReportText =
    R"(class=LocalSuite
test=passes
result=Success
test=failsAssert
Error in failsAssert, expect 中文 a equals b
    at AssertException (oh_modules/hypium/service.js:72:9)
    at anonymous (entry/src/test/LocalUnit.test.ets:9:22)
result=Failure
test=throwsError
Error in throwsError, planned error
    at anonymous (entry/src/test/LocalUnit.test.ets:12:13)
result=Error
class=SecondSuite
test=slow
result=Success
Tests run: 4, Failure: 1, Error: 1, Pass: 2, Ignore: 0
)";

const char* const localUnfinishedText = "class=A\ntest=one\n";

const char* const deviceReportText =
    R"(start ability successfully.

OHOS_REPORT_SUM: 2
OHOS_REPORT_STATUS: class=DeviceSuite


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: current=1
OHOS_REPORT_STATUS: stream=
OHOS_REPORT_STATUS: test=passes
OHOS_REPORT_STATUS_CODE: 1


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: current=1
OHOS_REPORT_STATUS: stream=
OHOS_REPORT_STATUS: test=passes
OHOS_REPORT_STATUS_CODE: 0
OHOS_REPORT_STATUS: consuming=2


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: stream=
OHOS_REPORT_STATUS: test=failsAssert
OHOS_REPORT_STATUS_CODE: 1


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: stack=    at AssertException @ohos/hypium (oh_modules/service.js:72:9)
    at anonymous entry (entry/src/ohosTest/ets/test/Ability.test.ets:9:22)
OHOS_REPORT_STATUS: stream=Error in failsAssert, expect 中文 a equals b
OHOS_REPORT_STATUS: test=failsAssert
OHOS_REPORT_STATUS_CODE: -2
OHOS_REPORT_STATUS: consuming=1


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: suiteconsuming=6


OHOS_REPORT_RESULT: stream=Tests run: 2, Failure: 1, Error: 0, Pass: 1, Ignore: 0
OHOS_REPORT_CODE: -1
OHOS_REPORT_STATUS: taskconsuming=6

TestFinished-ResultCode: 0
TestFinished-ResultMsg: your test finished!!!
user test finished.
)";

// The device report cut off at the status code that starts the failing case.
const char* const deviceCrashText =
    R"(start ability successfully.

OHOS_REPORT_SUM: 2
OHOS_REPORT_STATUS: class=DeviceSuite


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: current=1
OHOS_REPORT_STATUS: stream=
OHOS_REPORT_STATUS: test=passes
OHOS_REPORT_STATUS_CODE: 1


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: current=1
OHOS_REPORT_STATUS: stream=
OHOS_REPORT_STATUS: test=passes
OHOS_REPORT_STATUS_CODE: 0
OHOS_REPORT_STATUS: consuming=2


OHOS_REPORT_STATUS: class=DeviceSuite
OHOS_REPORT_STATUS: stream=
OHOS_REPORT_STATUS: test=failsAssert
OHOS_REPORT_STATUS_CODE: 1
)";

const char* const deviceProblemText =
    "TestFinished-ResultCode: -1\nTestFinished-ResultMsg: The specified module name is not found.\nuser test finished.\n";

}  // namespace

TEST_CASE(TestReportLocal) {
    const TestReport report = ParseLocalTestReport(String(localReportText));
    REQUIRE(report.cases.Count() == 4);
    CHECK_INTEGER(report.passedCount, 2);
    CHECK_INTEGER(report.failedCount, 2);
    CHECK_INTEGER(report.ignoredCount, 0);
    CHECK(report.finished);
    CHECK(report.problem.IsEmpty());

    const TestCaseResult& first = report.cases[0];
    CHECK_TEXT(first.suite.Data(), "LocalSuite");
    CHECK_TEXT(first.name.Data(), "passes");
    CHECK_TEXT(first.outcome.Data(), "passed");
    CHECK(first.message.IsEmpty());
    CHECK_INTEGER(first.stack.Count(), 0);

    const TestCaseResult& second = report.cases[1];
    CHECK_TEXT(second.suite.Data(), "LocalSuite");
    CHECK_TEXT(second.name.Data(), "failsAssert");
    CHECK_TEXT(second.outcome.Data(), "failed");
    CHECK_TEXT(second.message.Data(), "expect 中文 a equals b");
    REQUIRE(second.stack.Count() == 2);
    CHECK_TEXT(second.stack[0].Data(), "AssertException (oh_modules/hypium/service.js:72:9)");
    CHECK_TEXT(second.stack[1].Data(), "anonymous (entry/src/test/LocalUnit.test.ets:9:22)");

    const TestCaseResult& third = report.cases[2];
    CHECK_TEXT(third.name.Data(), "throwsError");
    CHECK_TEXT(third.outcome.Data(), "error");
    CHECK_TEXT(third.message.Data(), "planned error");
    CHECK_INTEGER(third.stack.Count(), 1);

    const TestCaseResult& fourth = report.cases[3];
    CHECK_TEXT(fourth.suite.Data(), "SecondSuite");
    CHECK_TEXT(fourth.name.Data(), "slow");
    CHECK_TEXT(fourth.outcome.Data(), "passed");
}

TEST_CASE(TestReportLocalUnfinished) {
    const TestReport report = ParseLocalTestReport(String(localUnfinishedText));
    REQUIRE(report.cases.Count() == 1);
    CHECK_TEXT(report.cases[0].suite.Data(), "A");
    CHECK_TEXT(report.cases[0].name.Data(), "one");
    CHECK_TEXT(report.cases[0].outcome.Data(), "unfinished");
    CHECK_INTEGER(report.passedCount, 0);
    CHECK_INTEGER(report.failedCount, 1);
    CHECK(!report.finished);
}

TEST_CASE(TestReportDevice) {
    const TestReport report = ParseDeviceTestReport(String(deviceReportText));
    REQUIRE(report.cases.Count() == 2);

    const TestCaseResult& first = report.cases[0];
    CHECK_TEXT(first.suite.Data(), "DeviceSuite");
    CHECK_TEXT(first.name.Data(), "passes");
    CHECK_TEXT(first.outcome.Data(), "passed");
    CHECK(first.message.IsEmpty());
    CHECK_INTEGER(first.stack.Count(), 0);
    CHECK_INTEGER(first.durationMilliseconds, 2);

    const TestCaseResult& second = report.cases[1];
    CHECK_TEXT(second.suite.Data(), "DeviceSuite");
    CHECK_TEXT(second.name.Data(), "failsAssert");
    CHECK_TEXT(second.outcome.Data(), "failed");
    CHECK_TEXT(second.message.Data(), "expect 中文 a equals b");
    REQUIRE(second.stack.Count() == 2);
    CHECK_TEXT(second.stack[0].Data(), "AssertException @ohos/hypium (oh_modules/service.js:72:9)");
    CHECK_TEXT(second.stack[1].Data(), "anonymous entry (entry/src/ohosTest/ets/test/Ability.test.ets:9:22)");
    CHECK_INTEGER(second.durationMilliseconds, 1);

    CHECK_INTEGER(report.passedCount, 1);
    CHECK_INTEGER(report.failedCount, 1);
    CHECK_INTEGER(report.ignoredCount, 0);
    CHECK(report.finished);
    CHECK(report.problem.IsEmpty());
}

TEST_CASE(TestReportDeviceProblem) {
    const TestReport report = ParseDeviceTestReport(String(deviceProblemText));
    CHECK_INTEGER(report.cases.Count(), 0);
    CHECK(!report.finished);
    CHECK_TEXT(report.problem.Data(), "The specified module name is not found.");
}

TEST_CASE(TestReportDeviceCrash) {
    const TestReport report = ParseDeviceTestReport(String(deviceCrashText));
    REQUIRE(report.cases.Count() == 2);
    CHECK_TEXT(report.cases[0].name.Data(), "passes");
    CHECK_TEXT(report.cases[0].outcome.Data(), "passed");
    CHECK_TEXT(report.cases[1].name.Data(), "failsAssert");
    CHECK_TEXT(report.cases[1].outcome.Data(), "unfinished");
    CHECK(!report.finished);
    CHECK_INTEGER(report.passedCount, 1);
    CHECK_INTEGER(report.failedCount, 1);
}

TEST_CASE(TestReportJson) {
    const TestReport report = ParseDeviceTestReport(String(deviceReportText));

    const JsonValue withoutPassed = TestReportToJson(report, false);
    CHECK_INTEGER(withoutPassed.GetInteger(String("total")), 2);
    CHECK_INTEGER(withoutPassed.GetInteger(String("passed")), 1);
    CHECK_INTEGER(withoutPassed.GetInteger(String("failed")), 1);
    CHECK_INTEGER(withoutPassed.GetInteger(String("ignored")), 0);
    const JsonValue* failures = withoutPassed.Find(String("failures"));
    REQUIRE(failures != nullptr);
    CHECK_INTEGER(failures->Count(), 1);
    const JsonValue& failure = failures->ItemAt(0);
    CHECK_TEXT(failure.GetText(String("case")).Data(), "failsAssert");
    CHECK_TEXT(failure.GetText(String("outcome")).Data(), "failed");
    CHECK_TEXT(failure.GetText(String("suite")).Data(), "DeviceSuite");
    CHECK(withoutPassed.Find(String("passedCases")) == nullptr);

    const JsonValue withPassed = TestReportToJson(report, true);
    const JsonValue* passedCases = withPassed.Find(String("passedCases"));
    REQUIRE(passedCases != nullptr);
    REQUIRE(passedCases->Count() == 1);
    CHECK_TEXT(passedCases->ItemAt(0).AsText().Data(), "DeviceSuite#passes");
}

}  // namespace HarmonyMcp
