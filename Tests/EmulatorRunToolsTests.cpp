#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/EmulatorRunTools.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const stoppedEmulatorText = "[{\"name\":\"Computer\",\"isRunning\":\"false\"}]";
const char* const runningEmulatorText = "[{\"name\":\"Computer\",\"isRunning\":\"true\"}]";
const char* const runningWithPort = R"json([{"name":"Computer","isRunning":true,"hw.hdc.port":12000}])json";

void AddRule(JsonValue& rules, const char* match, const char* output, int64_t uses) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), String(output));
    if (uses > 0) {
        rule.SetInteger(String("uses"), uses);
    }
    rules.Push(Move(rule));
}

JsonValue StartRules() {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", stoppedEmulatorText, 0);
    AddRule(rules, "-start", "", 0);
    return rules;
}

JsonValue StopRules() {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", runningEmulatorText, 1);
    AddRule(rules, "-list", stoppedEmulatorText, 0);
    AddRule(rules, "-stop", "Stop emulator Computer successfully", 0);
    return rules;
}

const Configuration* bootConfiguration = nullptr;

PortOwner BootPortOwner(uint16_t port) {
    PortOwner owner;
    owner.found = true;
    owner.processId = 42;
    owner.executable = bootConfiguration->EmulatorPath();
    owner.arguments.Push(owner.executable);
    owner.arguments.Push("-instancePath");
    owner.arguments.Push(bootConfiguration->emulatorInstancePath);
    owner.arguments.Push("-hdcport");
    owner.arguments.Push(String::FromInteger(port));
    owner.arguments.Push("-start");
    owner.arguments.Push(port == 12000 ? "Computer" : "Other");
    return owner;
}

OwnedPointer<Tool> StopWithOwner() {
    return CreateEmulatorStopTool(BootPortOwner);
}

OwnedPointer<Tool> SimulateWithOwner() {
    return CreateEmulatorSimulateTool(BootPortOwner);
}

int64_t currentOwnerPid = 0;

PortOwner ChangedOwner(uint16_t port) {
    PortOwner owner = BootPortOwner(port);
    owner.processId = ++currentOwnerPid;
    return owner;
}

JsonValue BootHdcRules() {
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "list targets", "127.0.0.1:12000\t\tTCP\tConnected\tlocalhost\thdc\n", 0);
    AddRule(rules, "bootevent", "true \n", 0);
    return rules;
}

bool HasCallLineContaining(const JsonValue& calls, const char* startText, const char* firstPart, const char* secondPart) {
    for (size_t i = 0; i < calls.Count(); ++i) {
        const String line = calls.ItemAt(i).GetText(String("line"));
        if (line.StartsWith(String(startText)) && line.Contains(String(firstPart)) && line.Contains(String(secondPart))) {
            return true;
        }
    }
    return false;
}

String SimulationLine(FakeDeveco& fake, const char* argumentsText) {
    JsonValue arguments;
    JsonParseError parseError;
    ParseJson(String(argumentsText), arguments, parseError);
    ToolContext context;
    context.configuration = &fake.Settings();
    OwnedPointer<Tool> tool = SimulateWithOwner();
    const ToolResult toolResult = tool->Execute(arguments, context);
    CHECK(!toolResult.IsError());
    const JsonValue calls = fake.EmulatorCalls();
    if (calls.Count() == 0) {
        return String();
    }
    return CallLine(calls, calls.Count() - 1);
}

}  // namespace

TEST_CASE(EmulatorStartTool) {
    FakeDeveco fake("EmulatorStartTool");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetEmulatorRules(StartRules().Serialize().Data());
    fake.SetHdcRules(BootHdcRules().Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateEmulatorStartTool(BootPortOwner),
                                       "{\"name\":\"Computer\",\"hdcPort\":12000,\"withoutWindow\":true,\"waitSeconds\":30}",
                                       &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("state")).Data(), "succeeded");
    const JsonValue* jobResult = data.Find(String("result"));
    REQUIRE(jobResult != nullptr);
    CHECK_TEXT(jobResult->GetText(String("device")).Data(), "127.0.0.1:12000");
    CHECK(jobResult->GetBoolean(String("ready")));
    const JsonValue calls = fake.EmulatorCalls();
    CHECK(HasCallLineContaining(calls, "-start Computer", "-hdcport 12000", "-noWindow"));
}

TEST_CASE(EmulatorStartWrongOwner) {
    FakeDeveco fake("EmulatorStartWrongOwner");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetEmulatorRules(StartRules().Serialize().Data());
    fake.SetHdcRules(BootHdcRules().Serialize().Replace("12000", "12002").Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateEmulatorStartTool(BootPortOwner),
        R"json({"name":"Computer","hdcPort":12002})json", &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("Cannot verify"));
    CHECK(!fake.HdcCalls().Serialize().Contains("bootevent"));
}

TEST_CASE(EmulatorStartUnknown) {
    FakeDeveco fake("EmulatorStartUnknown");
    REQUIRE(fake.IsReady());
    JsonValue emulatorRules = JsonValue::NewArray();
    AddRule(emulatorRules, "-list", "[Empty]", 0);
    fake.SetEmulatorRules(emulatorRules.Serialize().Data());
    JsonValue hdcRules = JsonValue::NewArray();
    AddRule(hdcRules, "list targets", "[Empty]", 0);
    fake.SetHdcRules(hdcRules.Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateEmulatorStartTool(), "{\"name\":\"Computer\",\"waitSeconds\":30}",
                                       &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("No emulator is named Computer."));
}

TEST_CASE(EmulatorStartFailsTool) {
    FakeDeveco fake("EmulatorStartFailsTool");
    REQUIRE(fake.IsReady());
    JsonValue emulatorRules = JsonValue::NewArray();
    AddRule(emulatorRules, "-list", stoppedEmulatorText, 0);
    JsonValue startRule = JsonValue::NewObject();
    startRule.SetText(String("match"), String("-start"));
    startRule.SetText(String("output"), String(""));
    startRule.SetInteger(String("exitCode"), 1);
    emulatorRules.Push(Move(startRule));
    fake.SetEmulatorRules(emulatorRules.Serialize().Data());
    fake.SetHdcRules(BootHdcRules().Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(CreateEmulatorStartTool(), "{\"name\":\"Computer\",\"hdcPort\":12000,\"waitSeconds\":30}",
                                       &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains(String("The emulator Computer did not start.")));
}

TEST_CASE(EmulatorStopTool) {
    FakeDeveco fake("EmulatorStopTool");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(BootHdcRules().Serialize().Data());
    fake.SetEmulatorRules(StopRules().Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(StopWithOwner(), "{\"name\":\"Computer\"}", &fake.Settings(), &jobs);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(data.GetText(String("name")).Data(), "Computer");
    CHECK(data.GetBoolean(String("stopped")));
}

TEST_CASE(EmulatorControlRespectsDeviceLock) {
    FakeDeveco fake("EmulatorControlRespectsDeviceLock");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(BootHdcRules().Serialize().Data());
    SystemLock held(DeviceLockName("127.0.0.1:12000"));
    REQUIRE(held.Lock(0, nullptr) == LockOutcome::Locked);
    JobManager jobs;
    const ToolResult stop = CallTool(WithBackgroundWait(StopWithOwner),
        R"json({"name":"Computer"})json", &fake.Settings(), &jobs);
    CHECK(stop.IsError());
    CHECK(TextOf(stop).Contains("Cannot reserve the device"));
    const ToolResult simulate = CallTool(WithBackgroundWait(SimulateWithOwner),
        R"json({"name":"Computer","action":"shake"})json", &fake.Settings(), &jobs);
    CHECK(simulate.IsError());
    CHECK(TextOf(simulate).Contains("Cannot reserve the device"));
    CHECK(fake.EmulatorCalls().Count() == 0);
}

TEST_CASE(EmulatorControlLocksMissingHdcTarget) {
    FakeDeveco fake("EmulatorControlLocksMissingHdcTarget");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(R"json([{"match":"list targets","output":"[Empty]","uses":1},
        {"match":"list targets","output":"[Fail] unavailable"}])json");
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", runningWithPort, 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    SystemLock held(DeviceLockName("127.0.0.1:12000"));
    REQUIRE(held.Lock(0, nullptr) == LockOutcome::Locked);
    JobManager jobs;
    const ToolResult stop = CallTool(WithBackgroundWait(StopWithOwner),
        R"json({"name":"Computer"})json", &fake.Settings(), &jobs);
    CHECK(stop.IsError());
    CHECK(TextOf(stop).Contains("Cannot reserve the device"));
    const ToolResult simulate = CallTool(WithBackgroundWait(SimulateWithOwner),
        R"json({"name":"Computer","action":"shake"})json", &fake.Settings(), &jobs);
    CHECK(simulate.IsError());
    CHECK(TextOf(simulate).Contains("Cannot reserve the device"));
    CHECK_INTEGER(fake.EmulatorCalls().Count(), 2);
    CHECK(!fake.EmulatorCalls().Serialize().Contains("-instance Computer"));
    CHECK(!fake.EmulatorCalls().Serialize().Contains("-stop Computer"));
}

TEST_CASE(EmulatorStopUsesVerifiedListenerWhenHdcFails) {
    FakeDeveco fake("EmulatorStopUsesVerifiedListenerWhenHdcFails");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(R"json([{"match":"list targets","output":"[Fail] unavailable"}])json");
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", runningWithPort, 3);
    AddRule(rules, "-list", stoppedEmulatorText, 0);
    AddRule(rules, "-stop", "Stop emulator Computer successfully", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    JobManager jobs;
    const ToolResult reply = CallTool(StopWithOwner(), R"json({"name":"Computer"})json", &fake.Settings(), &jobs);
    CHECK(!reply.IsError());
    CHECK(DataOf(reply).GetBoolean("stopped"));
    CHECK(fake.EmulatorCalls().Serialize().Contains("-stop Computer"));
}

TEST_CASE(EmulatorControlRejectsUnverifiedOrReplacedListener) {
    FakeDeveco fake("EmulatorControlRejectsUnverifiedOrReplacedListener");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(R"json([{"match":"list targets","output":"[Empty]"}])json");
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", runningEmulatorText, 1);
    AddRule(rules, "-list", R"json([{"name":"Computer","isRunning":true,"hw.hdc.port":12002}])json", 1);
    AddRule(rules, "-list", runningWithPort, 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    JobManager jobs;
    const char* args = R"json({"name":"Computer","action":"shake"})json";
    const ToolResult unknown = CallTool(SimulateWithOwner(), args, &fake.Settings(), &jobs);
    CHECK(unknown.IsError());
    CHECK(TextOf(unknown).Contains("Cannot verify"));
    const ToolResult wrong = CallTool(SimulateWithOwner(), args, &fake.Settings(), &jobs);
    CHECK(wrong.IsError());
    CHECK(TextOf(wrong).Contains("Cannot verify"));
    currentOwnerPid = 0;
    const ToolResult changed = CallTool(CreateEmulatorSimulateTool(ChangedOwner), args, &fake.Settings(), &jobs);
    CHECK(changed.IsError());
    CHECK(TextOf(changed).Contains("device changed"));
    CHECK(!fake.EmulatorCalls().Serialize().Contains("-instance Computer"));
}

TEST_CASE(EmulatorStopRejectsChangedPortInLastDetails) {
    FakeDeveco fake("EmulatorStopRejectsChangedPortInLastDetails");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(R"json([{"match":"list targets","output":"[Fail] unavailable"}])json");
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", runningWithPort, 2);
    AddRule(rules, "-list", R"json([{"name":"Computer","isRunning":true,"hw.hdc.port":12002}])json", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    JobManager jobs;
    const ToolResult result = CallTool(StopWithOwner(), R"json({"name":"Computer"})json", &fake.Settings(), &jobs);
    CHECK(result.IsError());
    CHECK(TextOf(result).Contains("device changed"));
    CHECK_INTEGER(fake.EmulatorCalls().Count(), 3);
    CHECK(!fake.EmulatorCalls().Serialize().Contains("-stop Computer"));
}

TEST_CASE(EmulatorSimulateArguments) {
    CHECK(CreateEmulatorSimulateTool()->Describe().destructive);
    FakeDeveco fake("EmulatorSimulateArguments");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(BootHdcRules().Serialize().Data());
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "", "Scenario simulation success.", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());

    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"rotate_left\"}").Data(),
               "-instance Computer -rotation left");
    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"battery\",\"percent\":37}").Data(),
               "-instance Computer -battery 37");
    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"charging\",\"enabled\":false}").Data(),
               "-instance Computer -batteryStatus 0");
    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"location\",\"city\":\"New York\"}").Data(),
               "-instance Computer -gps -city New York");
    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"location\",\"latitude\":40.5,\"longitude\":-74}").Data(),
               "-instance Computer -gps -latitude 40.500000 -longitude -74.000000");
    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"light\",\"lux\":300}").Data(),
               "-instance Computer -sensor -light 300.0");
    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"system_language\",\"language\":\"fr\"}").Data(),
               "-instance Computer -osLanguage 8");
    CHECK_TEXT(SimulationLine(fake, "{\"name\":\"Computer\",\"action\":\"route\",\"route\":\"cycling\"}").Data(),
               "-instance Computer -outdoorCycling");
}

TEST_CASE(EmulatorSimulateErrors) {
    FakeDeveco fake("EmulatorSimulateErrors");
    REQUIRE(fake.IsReady());
    bootConfiguration = &fake.Settings();
    fake.SetHdcRules(BootHdcRules().Serialize().Data());
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "", "Scenario simulation success.", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    JobManager jobs;

    const ToolResult batteryResult =
        CallTool(CreateEmulatorSimulateTool(), "{\"name\":\"Computer\",\"action\":\"battery\"}", &fake.Settings(), &jobs);
    CHECK(batteryResult.IsError());
    CHECK_TEXT(TextOf(batteryResult).Data(), "The action battery needs the parameter percent.");

    const ToolResult locationResult = CallTool(
        CreateEmulatorSimulateTool(), "{\"name\":\"Computer\",\"action\":\"location\",\"latitude\":40.5}", &fake.Settings(), &jobs);
    CHECK(locationResult.IsError());
    CHECK_TEXT(TextOf(locationResult).Data(), "The action location needs the parameter longitude.");

    const ToolResult windowResult = CallTool(CreateEmulatorSimulateTool(),
                                             "{\"name\":\"Computer\",\"action\":\"window_language\",\"language\":\"fr\"}",
                                             &fake.Settings(), &jobs);
    CHECK(windowResult.IsError());
    CHECK_TEXT(TextOf(windowResult).Data(), "The window of the emulator supports only zh_CN and en_US.");

    JsonValue failureRules = JsonValue::NewArray();
    JsonValue failureRule = JsonValue::NewObject();
    failureRule.SetText(String("match"), String(""));
    failureRule.SetText(String("errorOutput"),
                        String("Scenario simulation failed: Current device type does not support this scenario command: shake"));
    failureRules.Push(Move(failureRule));
    fake.SetEmulatorRules(failureRules.Serialize().Data());
    const ToolResult shakeResult =
        CallTool(SimulateWithOwner(), "{\"name\":\"Computer\",\"action\":\"shake\"}", &fake.Settings(), &jobs);
    CHECK(shakeResult.IsError());
    CHECK(TextOf(shakeResult).Contains(String("does not support this scenario command")));
}

}  // namespace HarmonyMcp
