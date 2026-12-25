#include "TestFramework.h"

#include "Adapters/HdcClient.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "FakeDeveco.h"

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
    CHECK_TEXT(outcome.output.Data(), "phone\n");
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    const JsonValue* arguments = calls.ItemAt(0).Find(String("arguments"));
    REQUIRE(arguments != nullptr);
    CHECK_INTEGER(arguments->Count(), 4);
    CHECK_TEXT(arguments->ItemAt(3).AsText().Data(), "param get x");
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
    CHECK_TEXT(outcome.problem.Data(), "hdc was not found. Run env_doctor for details.");
}

TEST_CASE(HdcTimeout) {
    FakeDeveco fake("HdcTimeout");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"slow\",\"delayMilliseconds\":5000}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.Run(MakeArguments("slow"), 1000);
    CHECK(!outcome.succeeded);
    CHECK_TEXT(outcome.problem.Data(), "hdc did not answer within 1 seconds.");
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

TEST_CASE(HdcReceiveOtherName) {
    FakeDeveco fake("HdcReceiveOtherName");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"file recv\",\"output\":\"FileTransfer finish\"}]");
    const HdcClient client(fake.Settings(), nullptr);
    const HdcOutcome outcome = client.ReceivePath(String("127.0.0.1:5555"), String("/data/a.txt"),
                                                  fake.ScratchDirectory() + String("\\\xE4\xB8\xAD.txt"), 10000);
    CHECK(!outcome.succeeded);
    CHECK(outcome.problem.StartsWith(String("The received file could not be renamed: ")));
    const JsonValue calls = fake.HdcCalls();
    REQUIRE(calls.Count() == 1);
    CHECK(calls.ItemAt(0).Find(String("line"))->AsText().Contains(String("file recv /data/a.txt harmonyMcp-")));
}

}  // namespace HarmonyMcp
