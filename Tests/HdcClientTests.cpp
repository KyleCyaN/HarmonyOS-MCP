#include "TestFramework.h"

#include "Adapters/HdcClient.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/WideString.h"
#include "FakeDeveco.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

Array<String> MakeArguments(const char* first, const char* second) {
    Array<String> arguments;
    arguments.Push(String(first));
    arguments.Push(String(second));
    return arguments;
}

Array<String> MakeArguments(const char* only) {
    Array<String> arguments;
    arguments.Push(String(only));
    return arguments;
}

}  // namespace

TEST_CASE(HdcParseDeviceList) {
    const String listed(
        "127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\r\n"
        "COM1\t\tUART\tReady\tunknown...\thdc\r\n");
    const Array<DeviceEntry> devices = ParseDeviceList(listed);
    CHECK_INTEGER(devices.Count(), 2);
    REQUIRE(devices.Count() == 2);
    CHECK_TEXT(devices[0].serial.Data(), "127.0.0.1:5555");
    CHECK_TEXT(devices[0].transport.Data(), "TCP");
    CHECK_TEXT(devices[0].state.Data(), "Connected");
    CHECK_TEXT(devices[0].host.Data(), "localhost");
    CHECK_TEXT(devices[1].serial.Data(), "COM1");
    CHECK_TEXT(devices[1].transport.Data(), "UART");
    CHECK_TEXT(devices[1].state.Data(), "Ready");

    CHECK_INTEGER(ParseDeviceList(String("[Empty]\r\n")).Count(), 0);
    CHECK_INTEGER(ParseDeviceList(String("")).Count(), 0);
}

TEST_CASE(HdcSerialRules) {
    CHECK(IsValidSerial(String("127.0.0.1:5555")));
    CHECK(IsValidSerial(String("ABC123")));
    CHECK(!IsValidSerial(String("")));
    CHECK(!IsValidSerial(String("-t")));
    CHECK(!IsValidSerial(String("a b")));
    CHECK(!IsValidSerial(String("a\tb")));
    String longSerial;
    for (int i = 0; i < 129; ++i) {
        longSerial.AppendCharacter('a');
    }
    CHECK(!IsValidSerial(longSerial));
}

TEST_CASE(HdcQuoting) {
    CHECK_TEXT(QuoteShellArgument(String("it's")).Data(), "'it'\\''s'");
    CHECK_TEXT(QuoteShellArgument(String("")).Data(), "''");
}

TEST_CASE(HdcJudge) {
    const HdcOutcome reported = JudgeHdcOutput(String("[Fail]Connect failed\r\n"), String(), 0);
    CHECK(!reported.succeeded);
    CHECK_TEXT(reported.problem.Data(), "hdc: Connect failed");

    const HdcOutcome fine = JudgeHdcOutput(String("ok"), String(), 0);
    CHECK(fine.succeeded);
    CHECK_TEXT(fine.output.Data(), "ok");

    const HdcOutcome exitFailure = JudgeHdcOutput(String(), String(), 2);
    CHECK(!exitFailure.succeeded);
    CHECK_TEXT(exitFailure.problem.Data(), "hdc: exit code 2");
}

TEST_CASE(HdcRunWithSerial) {
    FakeDeveco fake("HdcRunWithSerial");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"-t 127.0.0.1:5555 shell\",\"output\":\"phone\\n\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.Shell(String("127.0.0.1:5555"), String("param get x"), 10000);
    CHECK(outcome.succeeded);
    CHECK(outcome.started);
    CHECK_TEXT(outcome.output.Data(), "phone\n");
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    const JsonValue* arguments = calls.ItemAt(0).Find(String("arguments"));
    REQUIRE(arguments != nullptr);
    CHECK_INTEGER(arguments->Count(), 4);
    CHECK_TEXT(arguments->ItemAt(3).AsText().Data(), "param get x");
}

TEST_CASE(HdcRejectsIncompleteOrConflictingSelection) {
    FakeDeveco fake("HdcAmbiguousList");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const char* rows[] = {
        R"([{"match":"list targets","output":"one\t\tUSB\tConnected\nother\tTCP\n"}])",
        R"([{"match":"list targets","output":"one\t\tUSB\tConnected\n[Empty]\n"}])",
        R"([{"match":"list targets","output":"one\t\tUSB\tConnected\none\tUSB\tOffline\n"}])",
        R"([{"match":"list targets","output":"one\t\tUSB\tConnected\n\tTCP\tConnected\tlocalhost\n"}])",
        R"([{"match":"list targets","output":"one\tUSB\tConnected\nother\tUSB\t\tlocalhost\n"}])",
        R"([{"match":"list targets","output":"-bad\tUSB\tConnected\n"}])"
    };
    for (const char* rules : rows) {
        fake.SetHdcRules(rules);
        String serial;
        String problem;
        CHECK(!client.SelectDevice("", serial, problem));
        CHECK(serial.IsEmpty());
        CHECK(!problem.IsEmpty());
        CHECK(!client.SelectDevice("one", serial, problem));
        CHECK(serial.IsEmpty());
    }
}

TEST_CASE(HdcSelectDevice) {
    {
        FakeDeveco fake("HdcSelectNone");
        REQUIRE(fake.IsReady());
        fake.SetHdcRules("[{\"match\":\"list targets -v\",\"output\":\"[Empty]\\r\\n\"}]");
        const HdcClient client(fake.Settings(), nullptr);
        String serial;
        String problem;
        CHECK(!client.SelectDevice(String(), serial, problem));
        CHECK_TEXT(problem.Data(), "No device is connected. Start an emulator with emulator_start or connect a device with device_connect.");
    }
    {
        FakeDeveco fake("HdcSelectOne");
        REQUIRE(fake.IsReady());
        fake.SetHdcRules("[{\"match\":\"list targets -v\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\r\\nCOM1\\t\\tUART\\tReady\\tunknown...\\thdc\\r\\n\"}]");
        const HdcClient client(fake.Settings(), nullptr);
        String serial;
        String problem;
        CHECK(client.SelectDevice(String(), serial, problem));
        CHECK_TEXT(serial.Data(), "127.0.0.1:5555");
        CHECK(!client.SelectDevice(String("missing"), serial, problem));
        CHECK_TEXT(problem.Data(), "Device missing was not found. Use device_list to see all devices.");
        CHECK(!client.SelectDevice(String("COM1"), serial, problem));
        CHECK_TEXT(problem.Data(), "Device COM1 is not ready; its state is Ready.");
    }
    {
        FakeDeveco fake("HdcSelectTwo");
        REQUIRE(fake.IsReady());
        fake.SetHdcRules("[{\"match\":\"list targets -v\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\r\\n127.0.0.1:5556\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\r\\n\"}]");
        const HdcClient client(fake.Settings(), nullptr);
        String serial;
        String problem;
        CHECK(!client.SelectDevice(String(), serial, problem));
        CHECK_TEXT(problem.Data(), "Several devices are connected; choose one with the parameter device: 127.0.0.1:5555, 127.0.0.1:5556");
    }
}

TEST_CASE(HdcMissingProgram) {
    const Configuration configuration;
    const HdcClient client(configuration, nullptr);
    const HdcOutcome outcome = client.Run(MakeArguments("list", "targets"), 10000);
    CHECK(!outcome.succeeded);
    CHECK(!outcome.started);
    CHECK_TEXT(outcome.problem.Data(), "hdc was not found. Run env_doctor for details.");
}

TEST_CASE(HdcStartedDistinguishesCancelledBeforeStartAndDeviceFailure) {
    FakeDeveco fake("HdcStarted");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"([{"match":"shell","output":"[Fail]device unavailable"}])");
    Event cancel;
    const HdcClient client(fake.Settings(), &cancel);
    cancel.Signal();
    const HdcOutcome skipped = client.Shell("127.0.0.1:5555", "param get x", 10000);
    CHECK(!skipped.succeeded);
    CHECK(!skipped.started);
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
    const HdcOutcome rejected = client.ForCleanup().Shell("127.0.0.1:5555", "param get x", 10000);
    CHECK(!rejected.succeeded);
    CHECK(rejected.started);
    CHECK_INTEGER(fake.HdcCalls().Count(), 1);
}

TEST_CASE(HdcTimeout) {
    FakeDeveco fake("HdcTimeout");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"slow\",\"delayMilliseconds\":5000}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.Run(MakeArguments("slow"), 1000);
    CHECK(!outcome.succeeded);
    CHECK(outcome.started);
    CHECK_TEXT(outcome.problem.Data(), "hdc did not answer within 1 second.");
    const HdcOutcome fraction = client.Run(MakeArguments("slow"), 375);
    CHECK(!fraction.succeeded);
    CHECK_TEXT(fraction.problem.Data(), "hdc did not answer within 375 ms.");
}

TEST_CASE(HdcEncodeCommand) {
    CHECK_TEXT(EncodeShellCommand(String("echo 'a%b'\nls")).Data(), "echo 'a%b'\nls");
    CHECK_TEXT(EncodeShellCommand(String("echo '\xE4\xB8\xAD' 5%")).Data(),
               "eval \"$(printf 'echo \\047\\344\\270\\255\\047 5\\045')\"");
}

TEST_CASE(HdcShellEncodes) {
    FakeDeveco fake("HdcShellEncodes");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"shell\",\"output\":\"ok\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.Shell(String("127.0.0.1:5555"), String("echo \xE4\xB8\xAD"), 10000);
    CHECK(outcome.succeeded);
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    const JsonValue* arguments = calls.ItemAt(0).Find(String("arguments"));
    REQUIRE(arguments != nullptr);
    CHECK(arguments->ItemAt(3).AsText().StartsWith(String("eval \"$(printf '")));
}

TEST_CASE(HdcUniqueNames) {
    const String first = MakeUniqueName();
    const String second = MakeUniqueName();
    CHECK(first != second);
    CHECK(first.StartsWith(String("harmonyMcp-")));
    CHECK(second.StartsWith(String("harmonyMcp-")));
    CHECK(IsPlainAscii(first));
    CHECK(IsPlainAscii(second));
}

TEST_CASE(HdcSendPlain) {
    FakeDeveco fake("HdcSendPlain");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"file send\",\"output\":\"FileTransfer finish, Size:1\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.SendPath(String("127.0.0.1:5555"), String("F:\\a b\\x.txt"), String("/data/local/tmp/x.txt"), 10000);
    CHECK(outcome.succeeded);
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    CHECK_TEXT(calls.ItemAt(0).Find(String("line"))->AsText().Data(),
               "-t 127.0.0.1:5555 file send F:\\a b\\x.txt /data/local/tmp/x.txt");
}

TEST_CASE(HdcSendOtherDirectory) {
    FakeDeveco fake("HdcSendOtherDirectory");
    REQUIRE(fake.IsReady());
    const String directory = fake.ScratchDirectory() + String("\\\xE4\xB8\xAD") + String("x");
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(directory, systemError));
    const String filePath = JoinPath(directory, String("a.txt"));
    REQUIRE(WriteWholeFile(filePath, String("content"), systemError));
    fake.SetHdcRules("[{\"match\":\"file send\",\"output\":\"FileTransfer finish, Size:1\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.SendPath(String("127.0.0.1:5555"), filePath, String("/data/local/tmp/a.txt"), 10000);
    CHECK(outcome.succeeded);
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    const String line = calls.ItemAt(0).Find(String("line"))->AsText();
    CHECK(line.EndsWith(String("file send a.txt /data/local/tmp/a.txt")));
    CHECK(SamePath(calls.ItemAt(0).Find(String("directory"))->AsText(), NormalizePath(directory)));
}

TEST_CASE(HdcSendOtherName) {
    FakeDeveco fake("HdcSendOtherName");
    REQUIRE(fake.IsReady());
    const String cacheRoot = JoinPath(fake.ScratchDirectory(), String("Cache"));
    fake.Settings().cacheRoot = cacheRoot;
    const String localPath = JoinPath(fake.ScratchDirectory(), String("\xE4\xB8\xAD.txt"));
    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(fake.ScratchDirectory(), systemError));
    REQUIRE(WriteWholeFile(localPath, String("content"), systemError));
    fake.SetHdcRules("[{\"match\":\"shell\",\"output\":\"\"},{\"match\":\"file send\",\"output\":\"FileTransfer finish\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.SendPath(String("127.0.0.1:5555"), localPath, String("/data/local/tmp/a.txt"), 10000);
    CHECK(outcome.succeeded);
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() >= 1);
    CHECK(calls.ItemAt(calls.Count() - 1).Find(String("line"))->AsText().Contains(String("file send harmonyMcp-")));
    Array<DirectoryEntry> entries;
    REQUIRE(ListDirectory(JoinPath(cacheRoot, String("transfer")), entries, systemError));
    CHECK_INTEGER(entries.Count(), 0);

    fake.SetHdcRules("[{\"match\":\"shell\",\"output\":\"harmonyMcpDirectory\\n\"}]");
    const HdcOutcome directoryOutcome = client.SendPath(String("127.0.0.1:5555"), localPath, String("/data/local/tmp/dir"), 10000);
    CHECK(!directoryOutcome.succeeded);
    CHECK(directoryOutcome.problem.StartsWith(String("The device path is a directory.")));

    fake.Settings().cacheRoot.Clear();
    const HdcOutcome cacheOutcome = client.SendPath(String("127.0.0.1:5555"), localPath, String("/data/local/tmp/a.txt"), 10000);
    CHECK(!cacheOutcome.succeeded);
    CHECK(cacheOutcome.problem.Contains(String("set cacheRoot")));
}

TEST_CASE(HdcSendReadOnlyCopyIsRemovedEvenAfterFailure) {
    FakeDeveco fake("HdcReadOnlyTransfer");
    REQUIRE(fake.IsReady());
    const String root = fake.Settings().projectRoots[0];
    const String path = JoinPath(root, "\xE4\xB8\xAD.txt");
    const WideString native(ExtendedPath(path));
    uint32_t error = 0;
    REQUIRE(CreateDirectories(root, error));
    REQUIRE(WriteWholeFile(path, "payload", error));
    REQUIRE(SetFileAttributesW(native.Data(), FILE_ATTRIBUTE_READONLY));
    const HdcClient client(fake.Settings(), nullptr);
    for (int attempt = 0; attempt < 2; ++attempt) {
        fake.SetHdcRules(attempt == 0
            ? R"([{"match":"shell"},{"match":"file send","output":"FileTransfer finish"}])"
            : R"([{"match":"shell"},{"match":"file send","output":"[Fail]send failed"}])");
        const HdcOutcome result = client.SendPath("127.0.0.1:5555", path, "/data/local/tmp/data.txt", 10000);
        CHECK(result.succeeded == (attempt == 0));
        CHECK(result.started);
        if (attempt == 1) {
            CHECK(result.problem.Contains("send failed"));
        }
        Array<DirectoryEntry> entries;
        CHECK(ListDirectory(JoinPath(fake.Settings().cacheRoot, "transfer"), entries, error));
        CHECK(entries.IsEmpty());
        const DWORD attributes = GetFileAttributesW(native.Data());
        CHECK(attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0);
    }
    CHECK(SetFileAttributesW(native.Data(), FILE_ATTRIBUTE_NORMAL));
}

TEST_CASE(HdcSendRejectsRedirectedCacheSubdirectory) {
    FakeDeveco fake("HdcRedirectedTransfer");
    REQUIRE(fake.IsReady());
    const String root = fake.Settings().projectRoots[0];
    const String path = JoinPath(root, "\xE4\xB8\xAD.txt");
    const String other = JoinPath(root, "other");
    const String link = JoinPath(fake.Settings().cacheRoot, "transfer");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(other, error));
    REQUIRE(WriteWholeFile(path, "payload", error));
    const DWORD flags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (!CreateSymbolicLinkW(WideString(link).Data(), WideString(other).Data(), flags)) {
        const DWORD linkError = GetLastError();
        CHECK(linkError == ERROR_PRIVILEGE_NOT_HELD || linkError == ERROR_INVALID_PARAMETER || linkError == ERROR_ACCESS_DENIED);
        return;
    }
    fake.SetHdcRules(R"([{"match":"shell"},{"match":"file send","output":"FileTransfer finish"}])");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome result = client.SendPath("127.0.0.1:5555", path, "/data/local/tmp/data.txt", 10000);
    CHECK(!result.succeeded);
    CHECK(result.problem.Contains("redirected"));
    const JsonValue calls = fake.HdcCalls();
    for (size_t i = 0; i < calls.Count(); ++i) {
        CHECK(!calls.ItemAt(i).GetText("line").Contains("file send"));
    }
    Array<DirectoryEntry> entries;
    CHECK(ListDirectory(other, entries, error));
    CHECK(entries.IsEmpty());
    CHECK(RemoveEmptyDirectory(link, error));
}

TEST_CASE(HdcSendDevicePath) {
    FakeDeveco fake("HdcSendDevicePath");
    REQUIRE(fake.IsReady());
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.SendPath(String("127.0.0.1:5555"), String("F:\\a b\\x.txt"), String("/data/\xE4\xB8\xAD"), 10000);
    CHECK(!outcome.succeeded);
    CHECK(outcome.problem.StartsWith(String("hdc can only use device paths with ASCII characters")));
    CHECK_INTEGER(fake.HdcCalls().Count(), 0);
}

TEST_CASE(HdcSendUnconfirmed) {
    FakeDeveco fake("HdcSendUnconfirmed");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"file send\",\"output\":\"strange\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.SendPath(String("127.0.0.1:5555"), String("F:\\a b\\x.txt"), String("/data/local/tmp/x.txt"), 10000);
    CHECK(!outcome.succeeded);
    CHECK_TEXT(outcome.problem.Data(), "hdc did not confirm the transfer: strange");
}

TEST_CASE(HdcReceiveDirectoryCommitConflictPreservesFile) {
    FakeDeveco fake("HdcDirectoryCommitConflict");
    REQUIRE(fake.IsReady());
    const String parent = fake.Settings().projectRoots[0];
    const String target = JoinPath(parent, "existing");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(parent, error));
    REQUIRE(WriteWholeFile(target, "original", error));
    fake.SetHdcRules(R"([{"match":"file recv","output":"FileTransfer finish","receiveDirectory":true,"receiveContent":"data"}])");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.ReceivePath("127.0.0.1:5555", "/data/tree", target, 10000, true);
    CHECK(!outcome.succeeded);
    CHECK(outcome.started);
    CHECK(outcome.problem.Contains("could not be renamed"));
    String content;
    REQUIRE(ReadWholeFile(target, 64, content, error));
    CHECK_TEXT(content.Data(), "original");
    Array<DirectoryEntry> entries;
    REQUIRE(ListDirectory(parent, entries, error));
    CHECK_INTEGER(entries.Count(), 1);
}

TEST_CASE(HdcReceiveDirectoryCancellationCleansPartialTree) {
    FakeDeveco fake("HdcCancelledDirectory");
    REQUIRE(fake.IsReady());
    const String parent = fake.Settings().projectRoots[0];
    uint32_t error = 0;
    REQUIRE(CreateDirectories(parent, error));
    fake.SetHdcRules(R"([{"match":"file recv","output":"FileTransfer finish","receiveDirectory":true,"receiveContent":"data","delayMilliseconds":10000}])");
    Event cancel;
    const HdcClient client(fake.Settings(), &cancel);
    struct ReceiveCall {
        const HdcClient& client;
        String target;
        HdcOutcome outcome;
    };
    ReceiveCall call{client, JoinPath(parent, "copy"), HdcOutcome()};
    Thread worker;
    REQUIRE(worker.Start([](void* context) {
        ReceiveCall& current = *static_cast<ReceiveCall*>(context);
        current.outcome = current.client.ReceivePath("127.0.0.1:5555", "/data/tree", current.target, 15000);
    }, &call));
    bool started = false;
    for (int i = 0; i < 500 && !worker.Wait(10); ++i) {
        const JsonValue calls = fake.HdcCalls();
        if (calls.Count() == 1) {
            const String folder = calls.ItemAt(0).GetText("directory");
            if (FileExists(JoinPath(folder, "harmonyMcp-data\\nested\\data.txt"))) {
                started = true;
                break;
            }
        }
    }
    cancel.Signal();
    REQUIRE(worker.Wait(5000));
    CHECK(started);
    CHECK(!call.outcome.succeeded);
    CHECK(call.outcome.started);
    CHECK(call.outcome.problem.Contains("cancelled"));
    Array<DirectoryEntry> entries;
    REQUIRE(ListDirectory(parent, entries, error));
    CHECK(entries.IsEmpty());
}

TEST_CASE(HdcReceiveOtherName) {
    FakeDeveco fake("HdcReceiveOtherName");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"file recv\",\"output\":\"FileTransfer finish\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.ReceivePath(String("127.0.0.1:5555"), String("/data/a.txt"),
                                                  JoinPath(fake.Settings().projectRoots[0], "\xE4\xB8\xAD.txt"), 10000);
    CHECK(!outcome.succeeded);
    CHECK(outcome.problem.StartsWith(String("The received file could not be renamed: ")));
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    CHECK(calls.ItemAt(0).Find(String("line"))->AsText().Contains(String("file recv /data/a.txt harmonyMcp-")));
}

}  // namespace HarmonyMcp
