#include "TestFramework.h"

#include "Adapters/BuildTools.h"
#include "App/Configuration.h"
#include "Core/Path.h"
#include "Core/String.h"

namespace HarmonyMcp {

namespace {

const char* FindEnvironmentValue(const ProcessRequest& request, const char* name) {
    for (size_t i = 0; i < request.environment.Count(); ++i) {
        if (request.environment[i].name == name) {
            return request.environment[i].value.Data();
        }
    }
    return "";
}

}  // namespace

TEST_CASE(BuildStripCodes) {
    const String marked = String("\x1B" "[91m") + String("ERROR: a ") + String("\x1B" "[39m");
    CHECK_TEXT(StripTerminalCodes(marked).Data(), "ERROR: a ");
    CHECK_TEXT(StripTerminalCodes(String("abc\x1B" "[3")).Data(), "abc");
}

TEST_CASE(BuildSplitLocation) {
    String file;
    int64_t line = 0;
    int64_t column = 0;

    SplitLocation(String("F:/a/Index.ets:9:47"), file, line, column);
    CHECK_TEXT(file.Data(), "F:/a/Index.ets");
    CHECK_INTEGER(line, 9);
    CHECK_INTEGER(column, 47);

    SplitLocation(String("F:\\a\\module.json"), file, line, column);
    CHECK_TEXT(file.Data(), "F:\\a\\module.json");
    CHECK_INTEGER(line, 0);
    CHECK_INTEGER(column, 0);

    SplitLocation(String("F:\\a\\x.json5:12"), file, line, column);
    CHECK_TEXT(file.Data(), "F:\\a\\x.json5");
    CHECK_INTEGER(line, 12);
    CHECK_INTEGER(column, 0);
}

TEST_CASE(BuildArkTsErrors) {
    const String errorText =
        String("> hvigor \x1B" "[91m") + String("ERROR: Failed :entry:default@CompileArkTS... ") + String("\x1B" "[39m") + String("\n") +
        String("> hvigor \x1B" "[33m") + String("WARN: ") + String("\n") +
        String("\x1B" "[33m") + String("1 WARN: ") + String("\x1B" "[33m") + String("\x1B" "[33m") +
        String("ArkTS:WARN: For details about ArkTS syntax errors, see FAQs") + String("\x1B" "[39m") + String("\n") +
        String("\x1B" "[33m") + String("2 WARN: ") + String("\x1B" "[33m") + String("\x1B" "[33m") +
        String("ArkTS:WARN File: F:/P/entry/src/main/ets/entryability/EntryAbility.ets:6:17\n") +
        String(" Function may throw exceptions. Special handling is required.\n") +
        String("\x1B" "[39m") + String("\x1B" "[39m") + String("\n") +
        String("> hvigor \x1B" "[91m") + String("ERROR: ArkTS Compiler Error\n") +
        String("\x1B" "[31m") + String("1 ERROR: ") + String("\x1B" "[31m") +
        String("10605008 ArkTS Compiler Error\n") +
        String("\x1B" "[31m") + String("Error Message: Use explicit types instead of \"any\", \"unknown\" (arkts-no-any-unknown) At File: F:/P/entry/src/main/ets/pages/Index.ets:9:72\n") +
        String("\x1B" "[31m") + String("\x1B" "[39m") + String("\n") +
        String("\x1B" "[31m") + String("2 ERROR: ") + String("\x1B" "[31m") + String("10505001 ArkTS Compiler Error\n") +
        String("\x1B" "[31m") + String("Error Message: Type 'number' is not assignable to type 'string'. At File: F:/P/entry/src/main/ets/pages/Index.ets:9:47\n") +
        String("> hvigor \x1B" "[91m") + String("ERROR: BUILD FAILED in 9 s 393 ms ") + String("\x1B" "[39m");

    const BuildReport report = ParseBuildOutput(String(), errorText, false);
    CHECK(!report.succeeded);
    CHECK_TEXT(report.duration.Data(), "9 s 393 ms");
    CHECK_INTEGER(report.errorCount, 2);
    CHECK_INTEGER(report.warningCount, 1);
    REQUIRE(report.problems.Count() == 3);

    CHECK_TEXT(report.problems[0].severity.Data(), "error");
    CHECK_TEXT(report.problems[0].code.Data(), "10605008");
    CHECK_TEXT(report.problems[0].file.Data(), "F:/P/entry/src/main/ets/pages/Index.ets");
    CHECK_INTEGER(report.problems[0].line, 9);
    CHECK_INTEGER(report.problems[0].column, 72);
    CHECK_TEXT(report.problems[0].message.Data(),
               "Use explicit types instead of \"any\", \"unknown\" (arkts-no-any-unknown)");

    CHECK_TEXT(report.problems[1].code.Data(), "10505001");
    CHECK_TEXT(report.problems[1].message.Data(), "Type 'number' is not assignable to type 'string'.");
    CHECK_INTEGER(report.problems[1].line, 9);
    CHECK_INTEGER(report.problems[1].column, 47);

    CHECK_TEXT(report.problems[2].severity.Data(), "warning");
    CHECK_TEXT(report.problems[2].message.Data(),
               "Function may throw exceptions. Special handling is required.");
    CHECK_TEXT(report.problems[2].file.Data(),
               "F:/P/entry/src/main/ets/entryability/EntryAbility.ets");
    CHECK_INTEGER(report.problems[2].line, 6);
    CHECK_INTEGER(report.problems[2].column, 17);
}

TEST_CASE(BuildResourceError) {
    const String errorText =
        String("> hvigor ERROR: Tools execution failed.\n") +
        String("Error Code: 11211120\n") +
        String("Error: Resource Pack Error\n") +
        String("Error Message: The resource reference '$string:missing_label' is not defined. At file: F:\\P\\module.json\n");

    const BuildReport report = ParseBuildOutput(String(), errorText, false);
    CHECK(!report.succeeded);
    CHECK_INTEGER(report.errorCount, 1);
    REQUIRE(report.problems.Count() == 1);
    CHECK_TEXT(report.problems[0].severity.Data(), "error");
    CHECK_TEXT(report.problems[0].code.Data(), "11211120");
    CHECK_TEXT(report.problems[0].file.Data(), "F:\\P\\module.json");
    CHECK_INTEGER(report.problems[0].line, 0);
    CHECK_TEXT(report.problems[0].message.Data(),
               "The resource reference '$string:missing_label' is not defined.");
}

TEST_CASE(BuildErrorLocationOnNextLine) {
    const String errorText =
        String("> hvigor ERROR: 10505001 ArkTS Compiler Error\n") +
        String("Error Message: Type 'A' is not assignable to type 'B'.\n") +
        String("at File: F:/P/Index.ets:3:4\n");

    const BuildReport report = ParseBuildOutput(String(), errorText, false);
    CHECK(!report.succeeded);
    CHECK_INTEGER(report.errorCount, 1);
    REQUIRE(report.problems.Count() == 1);
    CHECK_TEXT(report.problems[0].severity.Data(), "error");
    CHECK_TEXT(report.problems[0].code.Data(), "10505001");
    CHECK_TEXT(report.problems[0].message.Data(), "Type 'A' is not assignable to type 'B'.");
    CHECK_TEXT(report.problems[0].file.Data(), "F:/P/Index.ets");
    CHECK_INTEGER(report.problems[0].line, 3);
    CHECK_INTEGER(report.problems[0].column, 4);

    const String appendedText =
        String("> hvigor ERROR: 10505001 ArkTS Compiler Error\n") +
        String("Error Message: First part\n") +
        String("second part. At File: F:/P/Index.ets:5:6\n");

    const BuildReport appended = ParseBuildOutput(String(), appendedText, false);
    CHECK(!appended.succeeded);
    CHECK_INTEGER(appended.errorCount, 1);
    REQUIRE(appended.problems.Count() == 1);
    CHECK_TEXT(appended.problems[0].severity.Data(), "error");
    CHECK_TEXT(appended.problems[0].message.Data(), "First part second part.");
    CHECK_TEXT(appended.problems[0].file.Data(), "F:/P/Index.ets");
    CHECK_INTEGER(appended.problems[0].line, 5);
    CHECK_INTEGER(appended.problems[0].column, 6);
}

TEST_CASE(BuildConfigError) {
    const String errorText =
        String("> hvigor ERROR: 00305008 Syntax Error\n") +
        String("Error Message: JSON5: invalid character '\\\"' at file: F:\\P\\entry\\build-profile.json5:1:26\n");

    const BuildReport report = ParseBuildOutput(String(), errorText, false);
    CHECK(!report.succeeded);
    CHECK_INTEGER(report.errorCount, 1);
    REQUIRE(report.problems.Count() == 1);
    CHECK_TEXT(report.problems[0].code.Data(), "00305008");
    CHECK_TEXT(report.problems[0].file.Data(), "F:\\P\\entry\\build-profile.json5");
    CHECK_INTEGER(report.problems[0].line, 1);
    CHECK_INTEGER(report.problems[0].column, 26);
    CHECK_TEXT(report.problems[0].message.Data(), "JSON5: invalid character '\\\"'");
}

TEST_CASE(BuildNativeError) {
    const String errorText =
        String("F:/P/entry/src/main/cpp/NativeEntry.cpp:8:23: error: use of undeclared identifier 'undefinedName'\n") +
        String("F:/P/entry/src/main/cpp/NativeEntry.cpp:8:23: error: use of undeclared identifier 'undefinedName'\n") +
        String("clang++: warning: argument unused during compilation: '-x'\n");

    const BuildReport report = ParseBuildOutput(String(), errorText, false);
    CHECK(!report.succeeded);
    CHECK_INTEGER(report.errorCount, 1);
    CHECK_INTEGER(report.warningCount, 0);
    REQUIRE(report.problems.Count() == 1);
    CHECK_TEXT(report.problems[0].severity.Data(), "error");
    CHECK_TEXT(report.problems[0].file.Data(), "F:/P/entry/src/main/cpp/NativeEntry.cpp");
    CHECK_INTEGER(report.problems[0].line, 8);
    CHECK_INTEGER(report.problems[0].column, 23);
    CHECK_TEXT(report.problems[0].message.Data(), "use of undeclared identifier 'undefinedName'");
}

TEST_CASE(BuildSucceeded) {
    const String standardOutput =
        String("> hvigor \x1B" "[32m") + String("BUILD SUCCESSFUL in 20 s 87 ms ") + String("\x1B" "[39m");
    const String errorText = String("> hvigor WARN: No signingConfig found for product default\n");

    const BuildReport report = ParseBuildOutput(standardOutput, errorText, true);
    CHECK(report.succeeded);
    CHECK_TEXT(report.duration.Data(), "20 s 87 ms");
    CHECK_INTEGER(report.errorCount, 0);
    CHECK_INTEGER(report.warningCount, 1);
}

TEST_CASE(BuildRejectsContradictorySummaries) {
    const String success("> hvigor BUILD SUCCESSFUL in 1 s");
    const String failure("> hvigor ERROR: BUILD FAILED in 2 s");
    const BuildReport mixed = ParseBuildOutput(success, failure, true);
    CHECK(!mixed.succeeded);
    CHECK(mixed.errorCount > 0);
    CHECK_TEXT(mixed.duration.Data(), "2 s");
    CHECK(!ParseBuildOutput(failure, success, true).succeeded);
    CHECK(!ParseBuildOutput(success + "\n" + failure, String(), true).succeeded);
    CHECK(!ParseBuildOutput("echo BUILD SUCCESSFUL in 1 s", String(), true).succeeded);
    CHECK(!ParseBuildOutput(success, String(), false).succeeded);
    CHECK(ParseBuildOutput(String(), success, true).succeeded);
    const BuildReport stdoutError = ParseBuildOutput("F:/P/Index.cpp:8:3: error: compilation failed", success, true);
    CHECK(!stdoutError.succeeded);
    REQUIRE(stdoutError.problems.Count() == 1);
    CHECK_TEXT(stdoutError.problems[0].file.Data(), "F:/P/Index.cpp");
    CHECK_INTEGER(stdoutError.problems[0].line, 8);
    const BuildReport stdoutWarning = ParseBuildOutput("> hvigor WARN: one warning\n" + success, String(), true);
    CHECK(stdoutWarning.succeeded);
    CHECK_INTEGER(stdoutWarning.warningCount, 1);
}

TEST_CASE(BuildRejectsLinkerErrorsWithoutLocations) {
    const String success("> hvigor BUILD SUCCESSFUL in 1 s");
    const BuildReport driver = ParseBuildOutput(success, "clang++: error: linker command failed with exit code 1", true);
    CHECK(!driver.succeeded);
    REQUIRE(driver.errorCount == 1 && driver.problems.Count() == 1);
    CHECK(driver.problems[0].message.Contains("linker command failed"));
    CHECK_INTEGER(driver.problems[0].line, 0);

    const BuildReport linker = ParseBuildOutput("ld.lld: error: undefined symbol: missingFunction", success, true);
    CHECK(!linker.succeeded);
    REQUIRE(linker.errorCount == 1 && linker.problems.Count() == 1);
    CHECK(linker.problems[0].message.Contains("undefined symbol: missingFunction"));
    CHECK_INTEGER(linker.problems[0].line, 0);

    const BuildReport ordinary = ParseBuildOutput("Generating help: error: example label\n" + success,
                                                  "clang++: warning: argument unused during compilation", true);
    CHECK(ordinary.succeeded);
    CHECK_INTEGER(ordinary.errorCount, 0);
}

TEST_CASE(BuildUnknownFailure) {
    const BuildReport report = ParseBuildOutput(String(), String(), false);
    CHECK(!report.succeeded);
    CHECK_INTEGER(report.errorCount, 1);
    REQUIRE(report.problems.Count() == 1);
    CHECK_TEXT(report.problems[0].severity.Data(), "error");
    CHECK_TEXT(report.problems[0].message.Data(), "The build failed without a known error message.");
}

TEST_CASE(BuildLintReport) {
    Array<BuildProblem> problems;
    const String reportText =
        String("[{\"filePath\":\"F:\\\\P\\\\Index.ets\",\"messages\":[{\"line\":9,\"column\":64,\"severity\":\"warn\",\"message\":\"Expected\",\"rule\":\"eqeqeq\"}]}]");
    CHECK(ParseLintReport(reportText, problems));
    CHECK_INTEGER(problems.Count(), 1);
    if (problems.Count() == 1) {
        CHECK_TEXT(problems[0].severity.Data(), "warning");
        CHECK_TEXT(problems[0].code.Data(), "eqeqeq");
        CHECK_TEXT(problems[0].message.Data(), "Expected");
        CHECK_TEXT(problems[0].file.Data(), "F:\\P\\Index.ets");
        CHECK_INTEGER(problems[0].line, 9);
        CHECK_INTEGER(problems[0].column, 64);
    }

    Array<BuildProblem> emptyProblems;
    CHECK(ParseLintReport(String("[]"), emptyProblems));
    CHECK_INTEGER(emptyProblems.Count(), 0);

    Array<BuildProblem> invalidProblems;
    CHECK(!ParseLintReport(String("{"), invalidProblems));
}

TEST_CASE(LintRejectsIncompleteRecords) {
    const char* const malformed[] = {
        "[null]", "[{}]", R"([{"filePath":"a.ets","messages":null}])",
        R"([{"messages":[]}])", R"([{"filePath":"test.ets","messages":[{}]}])",
        R"([{"filePath":"a.ets","messages":[{"severity":"warn","line":1,"column":2,"rule":"lint","message":"ok"}]},null])",
        R"([{"filePath":"a.ets","messages":[{"severity":"unknown","line":1,"column":2,"rule":"lint","message":"bad"}]}])"
    };
    for (const char* text : malformed) {
        Array<BuildProblem> problems;
        CHECK(!ParseLintReport(text, problems));
        CHECK(problems.IsEmpty());
    }
}

TEST_CASE(BuildDependencyList) {
    const String output =
        String("ohpm list\n") +
        String("\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80 ") + String("@ohos/lottie ") +
        String("\x1B" "[90m") + String("2.0.38") + String("\x1B" "[39m") + String("\n");

    const Array<InstalledDependency> dependencies = ParseDependencyList(output);
    CHECK_INTEGER(dependencies.Count(), 1);
    if (dependencies.Count() == 1) {
        CHECK_TEXT(dependencies[0].name.Data(), "@ohos/lottie");
        CHECK_TEXT(dependencies[0].version.Data(), "2.0.38");
    }

    const Array<InstalledDependency> empty = ParseDependencyList(String("\xE2\x94\x94\xE2\x94\x80\xE2\x94\x80 "));
    CHECK_INTEGER(empty.Count(), 0);
}

TEST_CASE(BuildOhpmError) {
    const String errorText =
        String("Error: 00617101 Fetch Pkg Info Failed\n") +
        String("Error Message: FetchPackageInfo: \"@ohos/x\" failed\n") +
        String("  Original Error: NOTFOUND package\n");

    CHECK_TEXT(ParseOhpmError(String(), errorText).Data(),
               "FetchPackageInfo: \"@ohos/x\" failed - NOTFOUND package");
}

TEST_CASE(BuildNodeRequest) {
    Configuration configuration;
    configuration.devecoHome = String("F:\\D");
    configuration.cacheRoot = String("F:\\C");

    Array<String> arguments;
    arguments.Push(String("--mode"));
    arguments.Push(String("module"));
    const ProcessRequest request = MakeNodeRequest(configuration, configuration.HvigorScriptPath(), arguments,
                                                   String("F:\\P"), nullptr, 120000);
    CHECK_TEXT(request.program.Data(), "F:\\D\\tools\\node\\node.exe");
    REQUIRE(request.arguments.Count() == 3);
    CHECK_TEXT(request.arguments[0].Data(), configuration.HvigorScriptPath().Data());
    CHECK_TEXT(request.arguments[1].Data(), "--mode");
    CHECK_TEXT(request.arguments[2].Data(), "module");
    CHECK_TEXT(request.workingDirectory.Data(), "F:\\P");
    CHECK_INTEGER(request.timeoutMilliseconds, 120000);
    CHECK_INTEGER(request.environment.Count(), 7);
    CHECK_TEXT(FindEnvironmentValue(request, "USERPROFILE"), "F:\\C\\home");
    CHECK(request.environment[0].name == String("DEVECO_SDK_HOME"));
    CHECK(request.environment[0].value == configuration.SdkPath());
    CHECK(request.environment[1].name == String("JAVA_HOME"));
    CHECK(request.environment[1].value == configuration.JavaHomePath());
    CHECK(request.environment[2].name == String("NODE_HOME"));
    CHECK(request.environment[2].value == String("F:\\D\\tools\\node"));
    CHECK(request.environment[3].name == String("PATH"));
    CHECK(request.environment[3].value.StartsWith(String("F:\\D\\jbr\\bin;F:\\D\\tools\\node;")));
    CHECK(request.environment[4].name == String("USERPROFILE"));
    CHECK(request.environment[5].name == String("HVIGOR_USER_HOME"));
    CHECK(request.environment[5].value == String("F:\\C\\hvigor"));
    CHECK(request.environment[6].name == String("npm_config_cache"));
    CHECK(request.environment[6].value == String("F:\\C\\npm"));

    Configuration withoutCache;
    withoutCache.devecoHome = String("F:\\D");
    const ProcessRequest plainRequest = MakeNodeRequest(withoutCache, withoutCache.OhpmScriptPath(), Array<String>(),
                                                        String("F:\\P"), nullptr, 0);
    CHECK_INTEGER(plainRequest.environment.Count(), 4);
}

TEST_CASE(BuildProblemsJson) {
    Array<BuildProblem> problems;
    BuildProblem first;
    first.severity = String("error");
    first.code = String("10605008");
    first.message = String("first");
    first.file = String("F:/P/Index.ets");
    first.line = 9;
    first.column = 72;
    problems.Push(first);

    BuildProblem second;
    second.severity = String("warning");
    second.message = String("second");
    problems.Push(second);

    BuildProblem third;
    third.severity = String("suggestion");
    third.message = String("third");
    problems.Push(third);

    const JsonValue json = ProblemsToJson(problems, 2);
    CHECK(json.IsArray());
    CHECK_INTEGER(json.Count(), 2);
    REQUIRE(json.Count() == 2);

    const JsonValue& item = json.ItemAt(0);
    CHECK_TEXT(item.GetText(String("severity")).Data(), "error");
    CHECK_TEXT(item.GetText(String("message")).Data(), "first");
    CHECK_TEXT(item.GetText(String("code")).Data(), "10605008");
    CHECK_TEXT(item.GetText(String("file")).Data(), "F:/P/Index.ets");
    CHECK_INTEGER(item.GetInteger(String("line")), 9);
    CHECK_INTEGER(item.GetInteger(String("column")), 72);

    const JsonValue& plain = json.ItemAt(1);
    CHECK(plain.IsObject());
    CHECK_INTEGER(plain.Count(), 2);
    CHECK_TEXT(plain.GetText(String("severity")).Data(), "warning");
    CHECK_TEXT(plain.GetText(String("message")).Data(), "second");
    CHECK(plain.Find(String("code")) == nullptr);
    CHECK(plain.Find(String("file")) == nullptr);
    CHECK(plain.Find(String("line")) == nullptr);
    CHECK(plain.Find(String("column")) == nullptr);
}

}  // namespace HarmonyMcp
