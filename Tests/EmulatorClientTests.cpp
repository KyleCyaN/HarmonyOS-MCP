#include "TestFramework.h"

#include "Adapters/EmulatorClient.h"
#include "App/Configuration.h"
#include "Core/Array.h"
#include "Core/String.h"
#include "FakeDeveco.h"

namespace HarmonyMcp {

TEST_CASE(EmulatorNames) {
    CHECK(IsValidEmulatorName(String("Mate 90 Pro")));
    CHECK(IsValidEmulatorName(String("a")));
    CHECK(IsValidEmulatorName(String("x_1.2-3")));

    CHECK(!IsValidEmulatorName(String("")));
    CHECK(!IsValidEmulatorName(String("-force")));
    CHECK(!IsValidEmulatorName(String(" a")));
    CHECK(!IsValidEmulatorName(String("a/b")));
    CHECK(!IsValidEmulatorName(String("a\"b")));
    CHECK(!IsValidEmulatorName(String("01234567890123456789012345678901234567890123456789012345678901234")));
}

TEST_CASE(EmulatorParseInstances) {
    Array<EmulatorInstance> nested;
    const String nestedText(
        "[{\"name\":\"Phone\",\"deviceType\":\"phone\",\"isRunning\":true,"
        "\"os\":{\"osVersion\":\"HarmonyOS 7.0.0(26.0.1)\"},\"hw\":{\"hdc\":{\"port\":10005}}}]");
    REQUIRE(ParseEmulatorInstances(nestedText, nested));
    CHECK_INTEGER(nested.Count(), 1u);
    if (nested.Count() == 1) {
        CHECK_TEXT(nested[0].name.Data(), "Phone");
        CHECK_TEXT(nested[0].deviceType.Data(), "phone");
        CHECK_TEXT(nested[0].osVersion.Data(), "HarmonyOS 7.0.0(26.0.1)");
        CHECK_INTEGER(nested[0].hdcPort, 10005);
        CHECK(nested[0].runningKnown);
        CHECK(nested[0].running);
    }

    Array<EmulatorInstance> flat;
    const String flatText(
        "[{\"name\":\"Phone\",\"isRunning\":\"false\",\"os.osVersion\":\"HarmonyOS 7.0.0(26.0.1)\","
        "\"hw.hdc.port\":\"notset\"}]");
    REQUIRE(ParseEmulatorInstances(flatText, flat));
    CHECK_INTEGER(flat.Count(), 1u);
    if (flat.Count() == 1) {
        CHECK_TEXT(flat[0].name.Data(), "Phone");
        CHECK_TEXT(flat[0].osVersion.Data(), "HarmonyOS 7.0.0(26.0.1)");
        CHECK_INTEGER(flat[0].hdcPort, 0);
        CHECK(flat[0].runningKnown);
        CHECK(!flat[0].running);
    }

    Array<EmulatorInstance> plain;
    REQUIRE(ParseEmulatorInstances(String("A\r\nB b\r\n"), plain));
    CHECK_INTEGER(plain.Count(), 2u);
    if (plain.Count() == 2) {
        CHECK_TEXT(plain[0].name.Data(), "A");
        CHECK_TEXT(plain[1].name.Data(), "B b");
        CHECK(!plain[0].runningKnown);
        CHECK(!plain[1].runningKnown);
    }

    Array<EmulatorInstance> empty;
    CHECK(ParseEmulatorInstances(String("[Empty]"), empty));
    CHECK_INTEGER(empty.Count(), 0u);

    Array<EmulatorInstance> broken;
    CHECK(!ParseEmulatorInstances(String("[{"), broken));
}

TEST_CASE(EmulatorParseImages) {
    Array<EmulatorImage> images;
    const String text(
        "[{\"SoftWareVersion\":\"7.0.0.130\",\"deviceType\":\"phone\",\"downloaded\":\"false\","
        "\"osVersion\":\"HarmonyOS 7.0.0(26.0.1)\",\"releaseType\":\"Release\",\"upgradable\":\"true\"}]");
    REQUIRE(ParseEmulatorImages(text, images));
    REQUIRE(images.Count() == 1);
    CHECK_TEXT(images[0].softwareVersion.Data(), "7.0.0.130");
    CHECK_TEXT(images[0].deviceType.Data(), "phone");
    CHECK_TEXT(images[0].osVersion.Data(), "HarmonyOS 7.0.0(26.0.1)");
    CHECK_TEXT(images[0].releaseType.Data(), "Release");
    CHECK(!images[0].downloaded);
    CHECK(images[0].upgradable);
}

TEST_CASE(EmulatorSilentCreateFailure) {
    FakeDeveco fake("EmulatorSilentCreateFailure");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules(
        "[{\"match\":\"-list\",\"output\":\"[Empty]\"},{\"match\":\"-create\",\"output\":\"\"}]");

    EmulatorClient client(fake.Settings(), nullptr);
    EmulatorCreateRequest request;
    request.name = "Phone";
    request.deviceType = "phone";
    request.osVersion = "HarmonyOS 7.0.0(26.0.1)";
    String problem;
    CHECK(!client.Create(request, problem));
    CHECK(problem.StartsWith(String("The emulator was not created")));

    request.name = "Phone-1";
    CHECK(!client.Create(request, problem));
    CHECK(problem.StartsWith(String("The name of a new emulator can contain only")));
}

TEST_CASE(EmulatorListUsesDirectories) {
    FakeDeveco fake("EmulatorListUsesDirectories");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules("[{\"match\":\"-list\",\"output\":\"[Empty]\"},{\"match\":\"-imageList\",\"output\":\"[]\"}]");

    Configuration settings = fake.Settings();
    settings.emulatorInstancePath = "F:\\Instances";
    settings.emulatorImageRoot = "F:\\Images";
    EmulatorClient client(settings, nullptr);

    Array<EmulatorInstance> instances;
    String problem;
    CHECK(client.ListInstances(instances, problem));
    Array<EmulatorImage> images;
    CHECK(client.ListImages(String("2in1"), images, problem));

    const JsonValue calls = fake.EmulatorCalls();
    REQUIRE(calls.Count() == 2);
    CHECK_TEXT(calls.ItemAt(0).GetText("line").Data(), "-list -details -instancePath F:\\Instances");
    CHECK_TEXT(calls.ItemAt(1).GetText("line").Data(), "-imageList -deviceType 2in1 -imageRoot F:\\Images");
}

TEST_CASE(EmulatorCreate) {
    FakeDeveco fake("EmulatorCreate");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules(
        "[{\"match\":\"-list\",\"uses\":1,\"output\":\"[Empty]\"},"
        "{\"match\":\"-list\",\"output\":\"[{\\\"name\\\":\\\"Phone\\\",\\\"isRunning\\\":false}]\"},"
        "{\"match\":\"-create\"}]");

    EmulatorClient client(fake.Settings(), nullptr);
    EmulatorCreateRequest request;
    request.name = "Phone";
    request.deviceType = "phone";
    request.osVersion = "HarmonyOS 7.0.0(26.0.1)";
    request.storageGigabytes = 8;
    String problem;
    CHECK(client.Create(request, problem));

    const JsonValue calls = fake.EmulatorCalls();
    REQUIRE(calls.Count() >= 2);
    const String line = calls.ItemAt(1).GetText("line");
    CHECK(line.StartsWith(String("-create Phone -deviceType phone -osVersion")));
    CHECK(line.Contains(String("-storage 8")));
}

TEST_CASE(EmulatorDeleteRunning) {
    FakeDeveco fake("EmulatorDeleteRunning");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules("[{\"match\":\"-list\",\"output\":\"[{\\\"name\\\":\\\"Phone\\\",\\\"isRunning\\\":true}]\"}]");

    EmulatorClient client(fake.Settings(), nullptr);
    String problem;
    CHECK(!client.Delete(String("Phone"), problem));
    CHECK_TEXT(problem.Data(), "The emulator Phone is running. Stop it first with emulator_stop.");
    CHECK_INTEGER(fake.EmulatorCalls().Count(), 1u);
}

TEST_CASE(EmulatorUnknownStateCannotAuthorizeDeleteOrStop) {
    FakeDeveco fake("EmulatorUnknownStateCannotAuthorizeDeleteOrStop");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules(R"json([{"match":"-list","output":"Phone\n","uses":1},
        {"match":"-list","output":"[{\"name\":\"Phone\",\"isRunning\":\"pending\"}]"}])json");
    EmulatorClient client(fake.Settings(), nullptr);
    String problem;
    CHECK(!client.Delete("Phone", problem));
    CHECK(problem.Contains("Cannot verify"));
    CHECK(!client.Delete("Phone", problem));
    CHECK(problem.Contains("Cannot verify"));
    CHECK(!client.Stop("Phone", 1000, problem));
    CHECK(problem.Contains("Cannot verify"));
    CHECK(fake.EmulatorCalls().Count() == 3);
    CHECK(!fake.EmulatorCalls().Serialize().Contains("-delete Phone"));
    CHECK(!fake.EmulatorCalls().Serialize().Contains("-stop Phone"));
}

TEST_CASE(EmulatorStopDoesNotAcceptUnknownPoll) {
    FakeDeveco fake("EmulatorStopDoesNotAcceptUnknownPoll");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules(R"json([{"match":"-list","output":"[{\"name\":\"Phone\",\"isRunning\":true}]","uses":1},
        {"match":"-list","output":"[{\"name\":\"Phone\"}]"},{"match":"-stop"}])json");
    EmulatorClient client(fake.Settings(), nullptr);
    String problem;
    CHECK(!client.Stop("Phone", 1000, problem));
    CHECK(problem.Contains("Cannot verify"));
}

TEST_CASE(EmulatorStop) {
    FakeDeveco fake("EmulatorStop");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules(
        "[{\"match\":\"-list\",\"uses\":1,\"output\":\"[{\\\"name\\\":\\\"Phone\\\",\\\"isRunning\\\":true}]\"},"
        "{\"match\":\"-list\",\"output\":\"[{\\\"name\\\":\\\"Phone\\\",\\\"isRunning\\\":false}]\"},"
        "{\"match\":\"-stop\"}]");

    EmulatorClient client(fake.Settings(), nullptr);
    String problem;
    CHECK(client.Stop(String("Phone"), 5000, problem));
}

TEST_CASE(EmulatorStopTimeoutIncludesInitialDetails) {
    FakeDeveco fake("EmulatorStopTimeoutIncludesInitialDetails");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules(R"json([{"match":"-list","output":"[{\"name\":\"Phone\",\"isRunning\":true}]","delayMilliseconds":1500},
        {"match":"-stop"}])json");
    const EmulatorClient client(fake.Settings(), nullptr);
    String problem;
    CHECK(!client.Stop("Phone", 200, problem));
    CHECK(problem.Contains("did not answer") || problem.Contains("Timed out"));
    CHECK(!fake.EmulatorCalls().Serialize().Contains("-stop Phone"));
}

TEST_CASE(EmulatorStartFails) {
    FakeDeveco fake("EmulatorStartFails");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules(
        "[{\"match\":\"-list\",\"output\":\"[{\\\"name\\\":\\\"Phone\\\",\\\"isRunning\\\":false}]\"},"
        "{\"match\":\"-start\",\"exitCode\":1}]");

    EmulatorClient client(fake.Settings(), nullptr);
    EmulatorStartRequest request;
    request.name = "Phone";
    String problem;
    CHECK(!client.Start(request, problem));
    CHECK(problem.StartsWith(String("The emulator Phone did not start.")));
    CHECK(problem.Contains(String("-license")));

    EmulatorStartRequest badPort;
    badPort.name = "Phone";
    badPort.hdcPort = 80;
    CHECK(!client.Start(badPort, problem));
    CHECK_TEXT(problem.Data(), "The hdc port must be between 10000 and 16555.");
}

TEST_CASE(EmulatorSimulateError) {
    FakeDeveco fake("EmulatorSimulateError");
    REQUIRE(fake.IsReady());
    fake.SetEmulatorRules("[{\"match\":\"\",\"errorOutput\":\"not started\",\"exitCode\":0}]");

    EmulatorClient client(fake.Settings(), nullptr);
    Array<String> arguments;
    const EmulatorOutcome outcome = client.Simulate(String("Phone"), arguments);
    CHECK(!outcome.succeeded);
    CHECK_TEXT(outcome.problem.Data(), "Emulator: not started");
}

}  // namespace HarmonyMcp
