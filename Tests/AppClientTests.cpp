#include "TestFramework.h"

#include "Adapters/AppClient.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "FakeDeveco.h"
#include "FakePortOwner.h"

namespace HarmonyMcp {

namespace {

const char* const sampleDetails =
    "com.example.demo:\r\n{\"name\":\"com.example.demo\",\"versionName\":\"1.2.0\",\"versionCode\":1002000,\"vendor\":\"example\",\"entryModuleName\":\"entry\",\"installTime\":1798144849989,\"updateTime\":1798144849990,\"reqPermissions\":[\"ohos.permission.INTERNET\"],\"applicationInfo\":{\"debug\":true,\"isSystemApp\":false,\"apiCompatibleVersion\":50005017,\"apiTargetVersion\":260001026},\"hapModuleInfos\":[{\"name\":\"extra\",\"mainAbility\":\"ExtraAbility\",\"abilityInfos\":[]},{\"name\":\"entry\",\"mainAbility\":\"EntryAbility\",\"abilityInfos\":[{\"name\":\"EntryAbility\",\"moduleName\":\"entry\",\"visible\":true}]}]}\r\n";
const char* const deviceSerial = "127.0.0.1:5555";

const FakeDeveco* watchedAppDevice = nullptr;

PortOwner ReplacedAfterAppCommand(uint16_t port) {
    PortOwner owner = FakeLocalPortOwner(port);
    if (watchedAppDevice && watchedAppDevice->HdcCalls().Count() > 0) {
        ++owner.created; // PID reuse must also be detected.
    }
    return owner;
}

struct TransferWatch {
    const FakeDeveco& fake;
    String cache;
    bool waitForCopy;
    bool replaced = false;
};

TransferWatch* watchedTransfer = nullptr;

PortOwner ReplacedAfterDirectoryProbe(uint16_t port) {
    PortOwner owner = FakeLocalPortOwner(port);
    if (watchedTransfer == nullptr) {
        return owner;
    }
    TransferWatch& watch = *watchedTransfer;
    if (!watch.replaced && watch.fake.HdcCalls().Serialize().Contains("harmonyMcpDirectory")) {
        Array<DirectoryEntry> entries;
        uint32_t error = 0;
        // The cache already contains one unrelated file. The replacement persists after cleanup.
        watch.replaced = !watch.waitForCopy || (ListDirectory(watch.cache, entries, error) && entries.Count() > 1);
    }
    if (watch.replaced) {
        ++owner.created;
    }
    return owner;
}

JsonValue MakeRule(const char* match, const char* output) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), String(output));
    return rule;
}

String MakeRules(const Array<JsonValue>& rules) {
    JsonValue list = JsonValue::NewArray();
    for (size_t i = 0; i < rules.Count(); ++i) {
        list.Push(rules[i]);
    }
    return list.Serialize();
}

String MakeSingleRule(const char* match, const char* output) {
    Array<JsonValue> rules;
    rules.Push(MakeRule(match, output));
    return MakeRules(rules);
}

String CallLineOfCall(const JsonValue& calls, size_t index) {
    const JsonValue& call = calls.ItemAt(index);
    return call.GetText(String("line"));
}

}  // namespace

TEST_CASE(AppNames) {
    CHECK(IsValidBundleName(String("com.example.demo")));
    CHECK(IsValidBundleName(String("a")));
    CHECK(!IsValidBundleName(String("")));
    CHECK(!IsValidBundleName(String("1a")));
    CHECK(!IsValidBundleName(String("com example")));
    CHECK(!IsValidBundleName(String("a;b")));
    CHECK(!IsValidBundleName(String("-a")));
    CHECK(IsValidComponentName(String("Entry_Ability-1")));
    CHECK(!IsValidComponentName(String("a b")));
}

TEST_CASE(AppErrors) {
    const String lockedStart =
        "error: failed to start ability.\r\n"
        "Error Code:10104001  Error Message:The specified ability does not exist\r\n"
        "Error cause: The specified Ability is not installed\r\n"
        "  Try the following:\r\n"
        "  > Check the ability name";
    CHECK_TEXT(
        DescribeDeviceError(lockedStart).Data(),
        "Error Code:10104001  Error Message:The specified ability does not exist Error cause: The specified Ability is not installed");
    CHECK_TEXT(
        DescribeDeviceError(String("error: failed to install bundle.\r\ncode:9568337\r\nerror: install parse unexpected.")).Data(),
        "code:9568337 install parse unexpected.");
    CHECK_TEXT(DescribeDeviceError(String("error: something")).Data(), "something");
    CHECK_TEXT(DescribeDeviceError(String("install bundle successfully.")).Data(), "");
}

TEST_CASE(AppScreenLockRequiresStartupDiagnostic) {
    const String lock = "error: failed to start ability.\r\nError Code:10106102  Error Message:locked\r\n";
    CHECK(IsScreenLockedError(lock));
    CHECK(IsScreenLockedError("Error Code: 10106102\n"));
    CHECK(!IsScreenLockedError("Error Code:101061020  Error Message:other"));
    CHECK(!IsScreenLockedError("start ability successfully.\n" + lock));
    CHECK(!IsScreenLockedError("OHOS_REPORT_STATUS: test=ok\n" + lock));
    CHECK(!IsScreenLockedError("TestFinished-ResultCode: 0\n" + lock));
    CHECK(!IsScreenLockedError("A case printed 10106102\n"));
}

TEST_CASE(AppLaunchChecksDeviceAgainBeforeRetry) {
    FakeDeveco fake("AppRetryReplaced");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeSingleRule("aa start", "error: failed to start ability.\nError Code:10106102  Error Message:locked").Data());
    String problem;
    LocalDeviceIdentity identity;
    REQUIRE(identity.Capture(deviceSerial, problem, ReplacedAfterAppCommand));
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient app(client, deviceSerial, &identity);
    LaunchRequest request;
    request.bundleName = "com.example.demo";
    request.abilityName = "EntryAbility";
    LaunchReport report;
    watchedAppDevice = &fake;
    const bool launched = app.Launch(request, report, problem);
    watchedAppDevice = nullptr;
    CHECK(!launched);
    CHECK(problem.Contains("changed"));
    CHECK_INTEGER(fake.HdcCalls().Count(), 1);
    CHECK(!fake.HdcCalls().Serialize().Contains("dircFling"));
}

TEST_CASE(AppInstallDoesNotSendOrRemoveOnReplacedDevice) {
    FakeDeveco fake("AppInstallReplaced");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeSingleRule("", "").Data());
    String problem;
    LocalDeviceIdentity identity;
    REQUIRE(identity.Capture(deviceSerial, problem, ReplacedAfterAppCommand));
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient app(client, deviceSerial, &identity);
    Array<String> paths;
    paths.Push("E:\\entry.hap");
    watchedAppDevice = &fake;
    const bool installed = app.Install(paths, problem);
    watchedAppDevice = nullptr;
    CHECK(!installed);
    CHECK(problem.Contains("changed"));
    CHECK(problem.Contains("Could not clean up"));
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    CHECK(CallLineOfCall(calls, 0).Contains("mkdir /data/local/tmp/"));
}

TEST_CASE(AppInstallRechecksDeviceAfterDirectoryProbeAndCopy) {
    for (int step = 0; step < 2; ++step) {
        FakeDeveco fake(step == 0 ? "AppReplacedAfterProbe" : "AppReplacedAfterCopy");
        REQUIRE(fake.IsReady());
        const String root = fake.Settings().projectRoots[0];
        const String package = JoinPath(root, "\xE4\xB8\xAD.hap");
        const String cache = JoinPath(fake.Settings().cacheRoot, "transfer");
        const String original = JoinPath(cache, "keep.txt");
        uint32_t error = 0;
        REQUIRE(CreateDirectories(root, error));
        REQUIRE(CreateDirectories(cache, error));
        REQUIRE(WriteWholeFile(package, "package", error));
        REQUIRE(WriteWholeFile(original, "keep", error));
        fake.SetHdcRules(R"([{"match":"file send","output":"FileTransfer finish"},{"match":""}])");
        String problem;
        LocalDeviceIdentity identity;
        REQUIRE(identity.Capture(deviceSerial, problem, ReplacedAfterDirectoryProbe));
        const HdcClient client(fake.Settings(), nullptr);
        const AppClient app(client, deviceSerial, &identity);
        Array<String> paths;
        paths.Push(package);
        TransferWatch watch{fake, cache, step != 0};
        watchedTransfer = &watch;
        const bool installed = app.Install(paths, problem);
        watchedTransfer = nullptr;
        CHECK(watch.replaced);
        CHECK(!installed);
        CHECK(problem.Contains("changed"));
        const JsonValue calls = fake.HdcCalls();
        CHECK(!calls.Serialize().Contains("file send"));
        CHECK(!calls.Serialize().Contains("bm install"));
        CHECK(!calls.Serialize().Contains("rm -rf"));
        REQUIRE(calls.Count() == 2);
        CHECK(CallLineOfCall(calls, 0).Contains("mkdir /data/local/tmp/"));
        CHECK(CallLineOfCall(calls, 1).Contains("harmonyMcpDirectory"));
        Array<DirectoryEntry> entries;
        REQUIRE(ListDirectory(cache, entries, error));
        CHECK_INTEGER(entries.Count(), 1);
        String content;
        REQUIRE(ReadWholeFile(original, 16, content, error));
        CHECK_TEXT(content.Data(), "keep");
        REQUIRE(ReadWholeFile(package, 16, content, error));
        CHECK_TEXT(content.Data(), "package");
    }
}

TEST_CASE(AppDetailsParse) {
    AppDetails details;
    String problem;
    REQUIRE(ParseAppDetails(String(sampleDetails), details, problem));
    CHECK(details.bundleName == String("com.example.demo"));
    CHECK(details.versionName == String("1.2.0"));
    CHECK_INTEGER(details.versionCode, 1002000);
    CHECK(details.vendor == String("example"));
    CHECK(details.entryModule == String("entry"));
    CHECK(details.mainAbility == String("EntryAbility"));
    CHECK_INTEGER(details.compatibleApiVersion, 17);
    CHECK_INTEGER(details.targetApiVersion, 26);
    CHECK_INTEGER(details.installTime, 1798144849989);
    CHECK_INTEGER(details.updateTime, 1798144849990);
    CHECK(details.isDebug);
    CHECK(!details.isSystemApp);
    CHECK_INTEGER(details.permissions.Count(), 1);
    CHECK_INTEGER(details.modules.Count(), 2);
    CHECK_INTEGER(details.abilities.Count(), 1);

    CHECK(!ParseAppDetails(String("error: failed to get information and the parameters may be wrong."), details, problem));
    CHECK(!ParseAppDetails(String("x"), details, problem));
}

TEST_CASE(AppList) {
    FakeDeveco fake("AppList");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeSingleRule("bm dump", "ID: 100:\r\n\tcom.example.demo\r\n\tcom.huawei.adminauth\r\n").Data());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));
    Array<String> bundleNames;
    String problem;
    REQUIRE(appClient.ListApps(bundleNames, problem));
    CHECK_INTEGER(bundleNames.Count(), 2);
    CHECK(bundleNames[0] == String("com.example.demo"));
    CHECK(bundleNames[1] == String("com.huawei.adminauth"));
}

TEST_CASE(AppInstall) {
    FakeDeveco fake("AppInstall");
    REQUIRE(fake.IsReady());
    const String packagePath = JoinPath(fake.ScratchDirectory(), String("Entry.HAP"));
    uint32_t fileError = 0;
    REQUIRE(WriteWholeFile(packagePath, String("package"), fileError));

    Array<JsonValue> rules;
    rules.Push(MakeRule("file send", "FileTransfer finish"));
    rules.Push(MakeRule("bm install", "install bundle successfully."));
    rules.Push(MakeRule("", ""));
    fake.SetHdcRules(MakeRules(rules).Data());

    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));
    Array<String> packagePaths;
    packagePaths.Push(packagePath);
    String problem;
    REQUIRE(appClient.Install(packagePaths, problem));
    CHECK(problem.IsEmpty());

    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() >= 4);
    String joined;
    for (size_t i = 0; i < calls.Count(); ++i) {
        joined.Append(CallLineOfCall(calls, i));
        joined.AppendCharacter('\n');
    }
    CHECK(joined.Contains(String("mkdir /data/local/tmp/harmonyMcp-")));
    CHECK(joined.Contains(String("/0.hap")));
    CHECK(joined.Contains(String("bm install -r -p /data/local/tmp/harmonyMcp-")));
    CHECK(joined.Contains(String("rm -rf /data/local/tmp/harmonyMcp-")));

    Array<JsonValue> failingRules;
    failingRules.Push(MakeRule("file send", "FileTransfer finish"));
    failingRules.Push(MakeRule(
        "bm install",
        "error: failed to install bundle.\r\ncode:9568337\r\nerror: install parse unexpected."));
    failingRules.Push(MakeRule("", ""));
    fake.SetHdcRules(MakeRules(failingRules).Data());
    String failingProblem;
    CHECK(!appClient.Install(packagePaths, failingProblem));
    CHECK(failingProblem == String("The app could not be installed: code:9568337 install parse unexpected."));
    const JsonValue failingCalls = fake.HdcCalls();
    REQUIRE(failingCalls.Count() > 0);
    CHECK(CallLineOfCall(failingCalls, failingCalls.Count() - 1).Contains(String("rm -rf")));
}

TEST_CASE(AppInstallCancellationCleansOnlyItsOwnDirectory) {
    for (size_t step = 0; step < 2; ++step) {
        FakeDeveco fake(step == 0 ? "AppCancelSend" : "AppCancelInstall");
        REQUIRE(fake.IsReady());
        Array<JsonValue> rules;
        rules.Push(MakeRule("file send", "FileTransfer finish"));
        rules.Push(MakeRule("bm install", "install bundle successfully."));
        rules[step].SetInteger("delayMilliseconds", 10000);
        rules.Push(MakeRule("", ""));
        fake.SetHdcRules(MakeRules(rules).Data());
        Event cancel;
        const HdcClient client(fake.Settings(), &cancel);
        const AppClient app(client, deviceSerial);
        struct InstallCall {
            const AppClient& app;
            String problem;
            bool installed;
        };
        InstallCall call{app, String(), false};
        Thread worker;
        REQUIRE(worker.Start([](void* context) {
            InstallCall& current = *static_cast<InstallCall*>(context);
            Array<String> paths;
            paths.Push("E:\\entry.hap");
            current.installed = current.app.Install(paths, current.problem);
        }, &call));
        const size_t beforeCleanup = step == 0 ? 2u : 3u;
        for (int i = 0; i < 500 && !worker.Wait(10); ++i) {
            if (fake.HdcCalls().Count() >= beforeCleanup) {
                break;
            }
        }
        cancel.Signal();
        REQUIRE(worker.Wait(5000));
        CHECK(!call.installed);
        CHECK(call.problem.Contains("cancelled"));
        const JsonValue calls = fake.HdcCalls();
        REQUIRE(calls.Count() == beforeCleanup + 1);
        const String create = CallLineOfCall(calls, 0);
        const size_t begin = create.IndexOf("/data/local/tmp/harmonyMcp-");
        const size_t end = create.IndexOf(" ||");
        REQUIRE(begin != String::notFound && end != String::notFound && begin < end);
        CHECK(CallLineOfCall(calls, beforeCleanup).Contains(String("rm -rf ") + create.Substring(begin, end - begin) + " ||"));
    }
}

TEST_CASE(AppInstallPreservesCleanupAndTransferFailures) {
    FakeDeveco fake("AppCleanupFailure");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient app(client, deviceSerial);
    Array<String> paths;
    paths.Push("E:\\entry.hap");
    String problem;
    fake.SetHdcRules(R"([{"match":"mkdir ","output":"harmonyMcpMkdirFailed"}])");
    CHECK(!app.Install(paths, problem));
    CHECK_INTEGER(fake.HdcCalls().Count(), 1);
    fake.SetHdcRules(R"([{"match":"file send","output":"[Fail]send failed"},{"match":"rm -rf","output":"harmonyMcpCleanupFailed"},{"match":""}])");
    CHECK(!app.Install(paths, problem));
    CHECK(problem.Contains("send failed"));
    CHECK(problem.Contains("Could not clean up"));
    CHECK_INTEGER(fake.HdcCalls().Count(), 4);
}

TEST_CASE(AppCommandsRequireMatchingSuccessAndExitStatus) {
    FakeDeveco fake("AppCommandStatus");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient app(client, deviceSerial);
    String problem;
    fake.SetHdcRules(R"([{"match":"force-stop","output":"force stop process successfully.","shellExitCode":1}])");
    CHECK(!app.Stop("com.example.demo", problem));
    CHECK(problem.Contains("exit code 1"));
    fake.SetHdcRules(R"([{"match":"bm uninstall","output":"uninstall bundle successfully.\nError Code:101\n"}])");
    CHECK(!app.Uninstall("com.example.demo", false, problem));
    fake.SetHdcRules(R"([{"match":"file send","output":"FileTransfer finish"},{"match":"bm install","output":"uninstall bundle successfully."},{"match":""}])");
    Array<String> paths;
    paths.Push("E:\\entry.hap");
    CHECK(!app.Install(paths, problem));
    CHECK(problem.Contains("could not be installed"));
}

TEST_CASE(AppStopAndUninstallRejectChangedListenerAfterCommand) {
    for (int i = 0; i < 2; ++i) {
        FakeDeveco target(i ? "AppStopReplaced" : "AppUninstallReplaced");
        REQUIRE(target.IsReady());
        target.SetHdcRules(MakeSingleRule("", i ? "force stop process successfully." : "uninstall bundle successfully.").Data());
        String problem;
        LocalDeviceIdentity identity;
        REQUIRE(identity.Capture(deviceSerial, problem, ReplacedAfterAppCommand));
        const HdcClient hdc(target.Settings(), nullptr);
        const AppClient app(hdc, deviceSerial, &identity);
        watchedAppDevice = &target;
        const bool accepted = i ? app.Stop("com.example.demo", problem) : app.Uninstall("com.example.demo", false, problem);
        watchedAppDevice = nullptr;
        CHECK(!accepted);
        CHECK(problem.Contains("changed"));
        CHECK_INTEGER(target.HdcCalls().Count(), 1);
    }
}

TEST_CASE(AppUninstall) {
    FakeDeveco fake("AppUninstall");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeSingleRule("bm uninstall", "uninstall bundle successfully.").Data());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));
    String problem;
    REQUIRE(appClient.Uninstall(String("com.example.demo"), true, problem));
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    const String command = CallLineOfCall(calls, 0);
    CHECK(command.Contains(" shell bm uninstall -n 'com.example.demo' -k\necho harmonyMcpExit-"));
    CHECK(command.EndsWith("=$?"));

    fake.SetHdcRules(MakeSingleRule(
        "bm uninstall",
        "error: failed to uninstall bundle.\r\ncode:9568386\r\nerror: uninstall missing installed bundle.").Data());
    String failingProblem;
    CHECK(!appClient.Uninstall(String("com.example.demo"), false, failingProblem));
}

TEST_CASE(AppLaunch) {
    FakeDeveco fake("AppLaunch");
    REQUIRE(fake.IsReady());
    Array<JsonValue> rules;
    rules.Push(MakeRule("pidof", "3443\r\n"));
    rules.Push(MakeRule("aa start", "start ability successfully."));
    fake.SetHdcRules(MakeRules(rules).Data());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));

    LaunchRequest request;
    request.bundleName = String("com.example.demo");
    request.abilityName = String("EntryAbility");
    LaunchParameter nameParameter;
    nameParameter.name = String("name");
    nameParameter.value = JsonValue::FromText(String("a b"));
    request.parameters.Push(nameParameter);
    LaunchParameter countParameter;
    countParameter.name = String("count");
    countParameter.value = JsonValue::FromInteger(5);
    request.parameters.Push(countParameter);
    LaunchParameter onParameter;
    onParameter.name = String("on");
    onParameter.value = JsonValue::FromBoolean(true);
    request.parameters.Push(onParameter);

    LaunchReport report;
    String problem;
    REQUIRE(appClient.Launch(request, report, problem));
    CHECK_INTEGER(report.processIds.Count(), 1);
    CHECK_INTEGER(report.processIds[0], 3443);
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() > 0);
    CHECK(CallLineOfCall(calls, 0).Contains(String(
        "aa start -a 'EntryAbility' -b 'com.example.demo' --ps 'name' 'a b' --pi 'count' 5 --pb 'on' true")));
}

TEST_CASE(AppLaunchMain) {
    FakeDeveco fake("AppLaunchMain");
    REQUIRE(fake.IsReady());
    Array<JsonValue> rules;
    rules.Push(MakeRule("bm dump", sampleDetails));
    rules.Push(MakeRule("pidof", "3443\r\n"));
    rules.Push(MakeRule("aa start", "start ability successfully."));
    fake.SetHdcRules(MakeRules(rules).Data());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));

    LaunchRequest request;
    request.bundleName = String("com.example.demo");
    LaunchReport report;
    String problem;
    REQUIRE(appClient.Launch(request, report, problem));
    CHECK(report.abilityName == String("EntryAbility"));
}

TEST_CASE(AppLaunchLocked) {
    FakeDeveco fake("AppLaunchLocked");
    REQUIRE(fake.IsReady());
    Array<JsonValue> unlockedRules;
    unlockedRules.Push(MakeRule("dircFling", "No Error\r\nstart ability successfully."));
    unlockedRules.Push(MakeRule("aa start", "error: failed to start ability.\r\nError Code:10106102  Error Message:locked"));
    unlockedRules.Push(MakeRule("pidof", "1"));
    fake.SetHdcRules(MakeRules(unlockedRules).Data());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));

    LaunchRequest request;
    request.bundleName = String("com.example.demo");
    request.abilityName = String("EntryAbility");
    LaunchReport report;
    String problem;
    REQUIRE(appClient.Launch(request, report, problem));
    CHECK(report.wasLocked);

    Array<JsonValue> lockedRules;
    lockedRules.Push(MakeRule("dircFling", "error: failed to start ability.\r\nError Code:10106102  Error Message:locked"));
    lockedRules.Push(MakeRule("aa start", "error: failed to start ability.\r\nError Code:10106102  Error Message:locked"));
    lockedRules.Push(MakeRule("pidof", "1"));
    fake.SetHdcRules(MakeRules(lockedRules).Data());
    LaunchReport lockedReport;
    String lockedProblem;
    CHECK(!appClient.Launch(request, lockedReport, lockedProblem));
    REQUIRE(lockedProblem.StartsWith(String("The screen of the device is locked.")));
}

TEST_CASE(AppStop) {
    FakeDeveco fake("AppStop");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeSingleRule("aa force-stop", "force stop process successfully.").Data());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));
    String problem;
    CHECK(appClient.Stop(String("com.example.demo"), problem));
}

TEST_CASE(AppProcessesRejectsFailedOrMalformedQuery) {
    FakeDeveco fake("AppProcessQuery");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient apps(client, deviceSerial);
    Array<int64_t> ids;
    String problem;
    const char* invalid[] = {
        R"([{"match":"pidof","output":"41 0\n"}])",
        R"([{"match":"pidof","output":"41 unavailable\n"}])",
        R"([{"match":"pidof","output":"41","shellExitCode":1}])",
        R"([{"match":"pidof","output":"","shellExitCode":127}])",
        R"([{"match":"pidof","output":"","rawCrashOutput":true}])"
    };
    for (const char* rules : invalid) {
        fake.SetHdcRules(rules);
        REQUIRE(!apps.FindProcesses("com.example.demo", ids, problem));
        CHECK(!problem.IsEmpty());
        CHECK(ids.IsEmpty());
    }
    fake.SetHdcRules(R"([{"match":"pidof","output":"","shellExitCode":1}])");
    CHECK(apps.FindProcesses("com.example.demo", ids, problem));
    CHECK(ids.IsEmpty());
}

TEST_CASE(AppProcesses) {
    FakeDeveco fake("AppProcesses");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(MakeSingleRule("pidof", "12 34\r\n").Data());
    const HdcClient client(fake.Settings(), nullptr);
    const AppClient appClient(client, String(deviceSerial));
    Array<int64_t> processIds;
    String problem;
    REQUIRE(appClient.FindProcesses(String("com.example.demo"), processIds, problem));
    CHECK_INTEGER(processIds.Count(), 2);
    CHECK_INTEGER(processIds[0], 12);
    CHECK_INTEGER(processIds[1], 34);

    fake.SetHdcRules(MakeSingleRule("pidof", "").Data());
    Array<int64_t> emptyIds;
    String emptyProblem;
    REQUIRE(appClient.FindProcesses(String("com.example.demo"), emptyIds, emptyProblem));
    CHECK_INTEGER(emptyIds.Count(), 0);
}

}  // namespace HarmonyMcp
