#include "TestFramework.h"

#include "Core/Process.h"
#include "Core/Thread.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

// PROCESS_HELPER_PATH uses forward slashes; Windows needs backslashes.
String HelperPath() {
    const char* raw = PROCESS_HELPER_PATH;
    String path;
    for (size_t i = 0; raw[i] != '\0'; ++i) {
        path.AppendCharacter(raw[i] == '/' ? '\\' : raw[i]);
    }
    return path;
}

void PushArgument(Array<String>& arguments, const char* text) {
    arguments.Push(String(text));
}

ProcessRequest MakeRequest(const char* mode) {
    ProcessRequest request;
    request.program = HelperPath();
    PushArgument(request.arguments, mode);
    return request;
}

String OutputAsTrimmed(const ProcessResult& result) {
    return result.output.Trim();
}

}  // namespace

TEST_CASE(ProcessChannelRequiresExplicitInheritance) {
    Event event;
    ProcessRequest request = MakeRequest("signal");
    request.arguments.Push(String::FromInteger(reinterpret_cast<intptr_t>(event.Handle())));
    request.inheritedHandles.Push(event.Handle());
    CHECK(RunProcess(request).status == ProcessStatus::StartFailed);
    REQUIRE(SetHandleInformation(event.Handle(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT));
    const ProcessResult allowed = RunProcess(request);
    CHECK(allowed.status == ProcessStatus::Completed && allowed.exitCode == 0);
    CHECK(event.IsSignaled());
    CHECK(!StartDetachedProcess(request, 0).started);
    request.keepChildrenAlive = true;
    CHECK(RunProcess(request).status == ProcessStatus::StartFailed);
}

TEST_CASE(ProcessChannelDoesNotLeakOtherEvents) {
    Event allowed;
    Event privateEvent;
    REQUIRE(SetHandleInformation(allowed.Handle(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT));
    REQUIRE(SetHandleInformation(privateEvent.Handle(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT));
    ProcessRequest request = MakeRequest("signal");
    request.arguments.Push(String::FromInteger(reinterpret_cast<intptr_t>(privateEvent.Handle())));
    request.inheritedHandles.Push(allowed.Handle());
    CHECK(RunProcess(request).status == ProcessStatus::Completed);
    CHECK(!privateEvent.IsSignaled());
}

TEST_CASE(ProcessCommandLineQuoting) {
    Array<String> arguments;
    PushArgument(arguments, "plain");
    PushArgument(arguments, "");
    PushArgument(arguments, "two words");
    PushArgument(arguments, "say \"hi\"");
    PushArgument(arguments, "tail\\");
    PushArgument(arguments, "dir with\\");
    PushArgument(arguments, "a\\\\\"b");
    const String line = BuildCommandLine(String("C:\\a b\\x.exe"), arguments);
    const char* expected = "\"C:\\a b\\x.exe\" plain \"\" \"two words\" \"say \\\"hi\\\"\" tail\\ \"dir with\\\\\" \"a\\\\\\\\\\\"b\"";
    String expectedText(expected);
    CHECK_TEXT(line.Data(), expectedText.Data());
}

TEST_CASE(ProcessEchoRoundTrip) {
    ProcessRequest request = MakeRequest("echo");
    PushArgument(request.arguments, "two words");
    PushArgument(request.arguments, "say \"hi\"");
    PushArgument(request.arguments, "dir with\\");
    request.arguments.Push(String("\xE9\xB8\xBF\xE8\x92\x99"));
    PushArgument(request.arguments, "");
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::Completed);
    CHECK_INTEGER(result.exitCode, 0u);
    const Array<String> lines = result.output.SplitLines();
    REQUIRE(lines.Count() == static_cast<size_t>(5));
    CHECK_TEXT(lines[0].Data(), "two words");
    CHECK_TEXT(lines[1].Data(), "say \"hi\"");
    CHECK_TEXT(lines[2].Data(), "dir with\\");
    CHECK_TEXT(lines[3].Data(), "\xE9\xB8\xBF\xE8\x92\x99");
    CHECK_TEXT(lines[4].Data(), "");
}

TEST_CASE(ProcessExitCode) {
    ProcessRequest request = MakeRequest("exit");
    PushArgument(request.arguments, "7");
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::Completed);
    CHECK_INTEGER(result.exitCode, 7u);
}

TEST_CASE(ProcessErrorStream) {
    ProcessRequest request = MakeRequest("error");
    PushArgument(request.arguments, "oops");
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::Completed);
    CHECK_INTEGER(result.exitCode, 3u);
    String trimmed = result.errorOutput.Trim();
    CHECK_TEXT(trimmed.Data(), "oops");
    CHECK(result.output.IsEmpty());
}

TEST_CASE(ProcessTimeout) {
    ProcessRequest request = MakeRequest("sleep");
    PushArgument(request.arguments, "10000");
    request.timeoutMilliseconds = 300;
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::TimedOut);
    CHECK(result.elapsedMilliseconds < static_cast<uint64_t>(5000));
}

namespace {

struct CancelContext {
    Event* event = nullptr;
};

void CancelThreadFunction(void* rawContext) {
    CancelContext* context = static_cast<CancelContext*>(rawContext);
    Sleep(200);
    context->event->Signal();
}

}  // namespace

TEST_CASE(ProcessCancel) {
    Event cancelEvent;
    CancelContext context;
    context.event = &cancelEvent;
    Thread cancelThread;
    REQUIRE(cancelThread.Start(CancelThreadFunction, &context));

    ProcessRequest request = MakeRequest("sleep");
    PushArgument(request.arguments, "10000");
    request.timeoutMilliseconds = 20000;
    request.cancelEvent = cancelEvent.Handle();
    const ProcessResult result = RunProcess(request);
    cancelThread.Join();
    CHECK(result.status == ProcessStatus::Cancelled);
    CHECK(result.started);
    const ProcessResult skipped = RunProcess(request);
    CHECK(skipped.status == ProcessStatus::Cancelled);
    CHECK(!skipped.started);
    CHECK(result.elapsedMilliseconds < static_cast<uint64_t>(5000));
}

TEST_CASE(ProcessOutputLimit) {
    ProcessRequest request = MakeRequest("flood");
    PushArgument(request.arguments, "1000000");
    request.maximumOutputBytes = 1000;
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::Completed);
    CHECK(result.output.Length() == static_cast<size_t>(1000));
    CHECK(result.outputTruncated);
}

TEST_CASE(ProcessLargeOutput) {
    ProcessRequest request = MakeRequest("flood");
    PushArgument(request.arguments, "5000000");
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::Completed);
    CHECK(result.output.Length() == static_cast<size_t>(5000000));
    CHECK(!result.outputTruncated);
}

TEST_CASE(ProcessEnvironment) {
    ProcessRequest addRequest = MakeRequest("variable");
    PushArgument(addRequest.arguments, "HARMONY_MCP_TEST_VALUE");
    EnvironmentEntry added;
    added.name = "HARMONY_MCP_TEST_VALUE";
    added.value = "hello";
    addRequest.environment.Push(added);
    const ProcessResult addedResult = RunProcess(addRequest);
    CHECK(addedResult.status == ProcessStatus::Completed);
    String addedOutput = OutputAsTrimmed(addedResult);
    CHECK_TEXT(addedOutput.Data(), "hello");

    ProcessRequest pathRequest = MakeRequest("variable");
    PushArgument(pathRequest.arguments, "Path");
    EnvironmentEntry pathEntry;
    pathEntry.name = "PATH";
    pathEntry.value = "C:\\custom";
    pathRequest.environment.Push(pathEntry);
    const ProcessResult pathResult = RunProcess(pathRequest);
    CHECK(pathResult.status == ProcessStatus::Completed);
    String pathOutput = OutputAsTrimmed(pathResult);
    CHECK_TEXT(pathOutput.Data(), "C:\\custom");
}

TEST_CASE(ProcessWorkingDirectory) {
    ProcessRequest request = MakeRequest("directory");
    request.workingDirectory = "C:\\Windows";
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::Completed);
    const String directory = OutputAsTrimmed(result).ToLower();
    CHECK_TEXT(directory.Data(), "c:\\windows");
}

TEST_CASE(ProcessStandardInputIsEmpty) {
    ProcessRequest request = MakeRequest("input");
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::Completed);
    String input = OutputAsTrimmed(result);
    CHECK_TEXT(input.Data(), "0");
}

TEST_CASE(ProcessStartFailure) {
    ProcessRequest request;
    request.program = "C:\\missing\\nothing.exe";
    const ProcessResult result = RunProcess(request);
    CHECK(result.status == ProcessStatus::StartFailed);
    CHECK(result.systemError != 0);
    const String description = DescribeSystemError(result.systemError);
    CHECK(!description.IsEmpty());
}

TEST_CASE(ProcessGrandchildDoesNotBlock) {
    ProcessRequest keepRequest = MakeRequest("spawn");
    PushArgument(keepRequest.arguments, "8000");
    keepRequest.keepChildrenAlive = true;
    keepRequest.timeoutMilliseconds = 8000;
    const ProcessResult keepResult = RunProcess(keepRequest);
    CHECK(keepResult.status == ProcessStatus::Completed);
    CHECK(keepResult.output.StartsWith(String("spawned")));
    CHECK(keepResult.elapsedMilliseconds < static_cast<uint64_t>(4000));

    ProcessRequest killRequest = MakeRequest("spawn");
    PushArgument(killRequest.arguments, "8000");
    killRequest.keepChildrenAlive = false;
    killRequest.timeoutMilliseconds = 8000;
    const ProcessResult killResult = RunProcess(killRequest);
    CHECK(killResult.status == ProcessStatus::Completed);
    CHECK(killResult.elapsedMilliseconds < static_cast<uint64_t>(3000));
}

TEST_CASE(DetachedEarlyExit) {
    ProcessRequest request = MakeRequest("exit");
    PushArgument(request.arguments, "5");
    const DetachedResult result = StartDetachedProcess(request, 5000);
    CHECK(result.started);
    CHECK(result.exitedEarly);
    CHECK_INTEGER(result.exitCode, 5u);
}

TEST_CASE(DetachedKeepsRunning) {
    ProcessRequest request = MakeRequest("sleep");
    PushArgument(request.arguments, "3000");
    const DetachedResult result = StartDetachedProcess(request, 200);
    CHECK(result.started);
    CHECK(!result.exitedEarly);
    CHECK(result.processIdentifier != 0);

    HANDLE processHandle = OpenProcess(SYNCHRONIZE, FALSE, result.processIdentifier);
    REQUIRE(processHandle != nullptr);
    CHECK_INTEGER(WaitForSingleObject(processHandle, 0), static_cast<long long>(WAIT_TIMEOUT));
    CHECK_INTEGER(WaitForSingleObject(processHandle, 10000), static_cast<long long>(WAIT_OBJECT_0));
    CloseHandle(processHandle);
}

TEST_CASE(DetachedStartFailure) {
    ProcessRequest request;
    request.program = "C:\\missing\\missing.exe";
    const DetachedResult result = StartDetachedProcess(request, 5000);
    CHECK(!result.started);
    CHECK(result.systemError != 0);
}

}  // namespace HarmonyMcp
