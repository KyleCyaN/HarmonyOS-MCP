#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/EmulatorManageTools.h"

namespace HarmonyMcp {

namespace {

const char* const oneImage =
    R"json([{"SoftWareVersion":"7.0.0.130","deviceType":"2in1","downloaded":"true","osVersion":"HarmonyOS 7.0.0(26.0.1)","releaseType":"Release","upgradable":"false"}])json";
const char* const oneEmulator =
    R"json([{"name":"Computer","deviceType":"2in1","isRunning":"false","os.osVersion":"HarmonyOS 7.0.0(26.0.1)","instancePath":"F:/E/Computer"}])json";

// uses only when greater than 0.
void AddRule(JsonValue& rules, const char* match, const char* output, int64_t uses) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), String(output));
    if (uses > 0) {
        rule.SetInteger(String("uses"), uses);
    }
    rules.Push(Move(rule));
}

}  // namespace

TEST_CASE(EmulatorListTool) {
    FakeDeveco fake("EmulatorListTool");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", oneEmulator, 0);
    AddRule(rules, "-imageList", oneImage, 0);
    fake.SetEmulatorRules(rules.Serialize().Data());

    const ToolResult plainResult = CallTool(CreateEmulatorListTool(), "{}", &fake.Settings(), nullptr);
    REQUIRE(!plainResult.IsError());
    const JsonValue plainData = DataOf(plainResult);
    const JsonValue* emulators = plainData.Find(String("emulators"));
    REQUIRE(emulators != nullptr);
    REQUIRE(emulators->Count() == static_cast<size_t>(1));
    const JsonValue& emulator = emulators->ItemAt(0);
    CHECK_TEXT(emulator.GetText("name").Data(), "Computer");
    CHECK(!emulator.GetBoolean("running", true));
    CHECK(plainData.Find(String("images")) == nullptr);

    const ToolResult imagesResult = CallTool(CreateEmulatorListTool(), "{\"images\":true}", &fake.Settings(), nullptr);
    REQUIRE(!imagesResult.IsError());
    const JsonValue imagesData = DataOf(imagesResult);
    const JsonValue* images = imagesData.Find(String("images"));
    REQUIRE(images != nullptr);
    REQUIRE(images->Count() == static_cast<size_t>(1));
    CHECK(images->ItemAt(0).GetBoolean("downloaded"));
}

TEST_CASE(EmulatorCreateTool) {
    FakeDeveco fake("EmulatorCreateTool");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-imageList", oneImage, 0);
    AddRule(rules, "-list", "[Empty]", 1);
    AddRule(rules, "-list", oneEmulator, 0);
    AddRule(rules, "-create", "Device create success.", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());

    const ToolResult result = CallTool(
        CreateEmulatorCreateTool(),
        "{\"name\":\"Computer\",\"deviceType\":\"2in1\",\"memoryGigabytes\":8}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean("created"));
    CHECK_TEXT(data.GetText("osVersion").Data(), "HarmonyOS 7.0.0(26.0.1)");
}

TEST_CASE(EmulatorCreateWithoutImage) {
    FakeDeveco fake("EmulatorCreateWithoutImage");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-imageList", "[]", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());

    const ToolResult result = CallTool(
        CreateEmulatorCreateTool(),
        "{\"name\":\"A\",\"deviceType\":\"phone\"}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("No downloaded system image fits the type phone")));
}

TEST_CASE(EmulatorCreateSystemDrive) {
    FakeDeveco fake("EmulatorCreateSystemDrive");
    REQUIRE(fake.IsReady());
    fake.Settings().allowSystemDrive = false;
    fake.Settings().emulatorInstancePath.Clear();

    const ToolResult result = CallTool(
        CreateEmulatorCreateTool(),
        "{\"name\":\"Computer\",\"deviceType\":\"2in1\"}",
        &fake.Settings(),
        nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("emulatorInstancePath is not set")));
    CHECK_INTEGER(fake.EmulatorCalls().Count(), 0);
}

TEST_CASE(EmulatorDeleteTool) {
    FakeDeveco fake("EmulatorDeleteTool");
    REQUIRE(fake.IsReady());
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-list", oneEmulator, 1);
    AddRule(rules, "-list", "[Empty]", 0);
    AddRule(rules, "-delete", "Device delete success.", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());

    const ToolResult unconfirmedResult = CallTool(
        CreateEmulatorDeleteTool(),
        "{\"name\":\"Computer\"}",
        &fake.Settings(),
        nullptr);
    CHECK(unconfirmedResult.IsError());
    CHECK(TextOf(unconfirmedResult).Contains(String("confirm=true")));
    CHECK_INTEGER(fake.EmulatorCalls().Count(), 0);

    const ToolResult confirmedResult = CallTool(
        CreateEmulatorDeleteTool(),
        "{\"name\":\"Computer\",\"confirm\":true}",
        &fake.Settings(),
        nullptr);
    REQUIRE(!confirmedResult.IsError());
    CHECK(DataOf(confirmedResult).GetBoolean("deleted"));
}

TEST_CASE(EmulatorImageInstallChecksOutputAndSoftwareVersion) {
    FakeDeveco fake("EmulatorImageInstallChecksOutputAndSoftwareVersion");
    REQUIRE(fake.IsReady());
    JobManager jobs;
    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-install", "Currently, this capability is available only in the Chinese mainland.", 1);
    JsonValue refusal = JsonValue::NewObject();
    refusal.SetText("match", "-install");
    refusal.SetText("errorOutput", "Currently, this capability is available only in the Chinese mainland.");
    refusal.SetInteger("uses", 1);
    rules.Push(refusal);
    JsonValue warning = JsonValue::NewObject();
    warning.SetText("match", "-install");
    warning.SetText("errorOutput", "qt.network.monitor: Could not get the INetworkConnection instance for the adapter GUID.");
    rules.Push(warning);
    AddRule(rules, "-imageList", oneImage, 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    const char* args = R"json({"deviceType":"2in1","osVersion":"7.0.0.130","confirm":true,"waitSeconds":20})json";
    const ToolResult denied = CallTool(CreateEmulatorImageInstallTool(), args, &fake.Settings(), &jobs);
    REQUIRE(denied.IsError());
    const JsonValue failure = DataOf(denied);
    REQUIRE(failure.Find("result"));
    CHECK_TEXT(failure.Find("result")->GetText("reason").Data(), "regionUnavailable");
    const ToolResult refused = CallTool(CreateEmulatorImageInstallTool(), args, &fake.Settings(), &jobs);
    REQUIRE(refused.IsError());
    const JsonValue refusalData = DataOf(refused);
    REQUIRE(refusalData.Find("result"));
    CHECK_TEXT(refusalData.Find("result")->GetText("reason").Data(), "regionUnavailable");
    const ToolResult success = CallTool(CreateEmulatorImageInstallTool(), args, &fake.Settings(), &jobs);
    REQUIRE(!success.IsError());
    const JsonValue data = DataOf(success);
    REQUIRE(data.Find("result"));
    CHECK_TEXT(data.Find("result")->GetText("osVersion").Data(), "HarmonyOS 7.0.0(26.0.1)");
}

TEST_CASE(EmulatorImageInstallReservesStoreAcrossVersionAliases) {
    FakeDeveco fake("EmulatorImageInstallReservesStoreAcrossVersionAliases");
    REQUIRE(fake.IsReady());
    CHECK(CreateEmulatorImageInstallTool()->Describe().destructive);
    CHECK(!CreateEmulatorImageInstallTool()->Describe().idempotent);
    JsonValue rules = JsonValue::NewArray();
    JsonValue install = JsonValue::NewObject();
    install.SetText("match", "-install");
    install.SetInteger("delayMilliseconds", 1800);
    rules.Push(install);
    AddRule(rules, "-imageList", oneImage, 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    JobManager jobs;
    const ToolResult first = CallTool(CreateEmulatorImageInstallTool(),
        R"json({"deviceType":"2in1","osVersion":"HarmonyOS 7.0.0(26.0.1)","confirm":true,"waitSeconds":0})json",
        &fake.Settings(), &jobs);
    REQUIRE(!first.IsError());
    Event pause;
    for (int i = 0; i < 100 && fake.EmulatorCalls().Count() == 0; ++i) {
        (void)pause.Wait(20);
    }
    REQUIRE(fake.EmulatorCalls().Count() == 1);
    const ToolResult second = CallTool(CreateEmulatorImageInstallTool(),
        R"json({"deviceType":"2in1","osVersion":"7.0.0.130","confirm":true})json", &fake.Settings(), &jobs);
    CHECK(second.IsError());
    CHECK(TextOf(second).Contains("Cannot reserve the emulator image"));
    const ToolResult create = CallTool(CreateEmulatorCreateTool(),
        R"json({"name":"Another","deviceType":"2in1"})json", &fake.Settings(), &jobs);
    CHECK(create.IsError());
    CHECK(TextOf(create).Contains("Cannot reserve the emulator image"));
    JobSnapshot finalSnapshot;
    REQUIRE(jobs.Snapshot(DataOf(first).GetText("jobId"), finalSnapshot, 10000));
    CHECK(finalSnapshot.state == JobState::Succeeded);
    CHECK_INTEGER(fake.EmulatorCalls().Count(), 2);
}

namespace {

void CheckImageFailure(const char* name, const char* diagnostic, const char* expected, bool hasFile, bool recover) {
    FakeDeveco fake(name);
    REQUIRE(fake.IsReady());
    JobManager jobs;
    JsonValue rules = JsonValue::NewArray();
    JsonValue failure = JsonValue::NewObject();
    failure.SetText("match", "-install");
    failure.SetText("errorOutput", diagnostic);
    if (recover) {
        failure.SetInteger("uses", 2);
        failure.SetInteger("exitCode", 1);
    }
    rules.Push(Move(failure));
    AddRule(rules, "-install", "", 0);
    AddRule(rules, "-imageList", oneImage, 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    const String store = JoinPath(fake.Settings().emulatorImageRoot, "system-image");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(JoinPath(store, "version\\target"), error));
    if (hasFile) {
        REQUIRE(WriteWholeFile(JoinPath(store, "version\\target\\system.img"), "existing", error));
    }
    const ToolResult reply = CallTool(CreateEmulatorImageInstallTool(),
        R"({"deviceType":"2in1","osVersion":"7.0.0.130","confirm":true,"waitSeconds":20})",
        &fake.Settings(), &jobs);
    const JsonValue data = DataOf(reply);
    const JsonValue* result = data.Find("result");
    REQUIRE(result != nullptr);
    if (recover) {
        REQUIRE(!reply.IsError());
        CHECK(result->GetBoolean("downloaded"));
        CHECK_TEXT(result->GetText("retryReason").Data(), expected);
        CHECK_INTEGER(result->GetInteger("attempts"), 3);
        CHECK_INTEGER(fake.EmulatorCalls().Count(), 4);
    } else {
        CHECK(reply.IsError());
        CHECK_TEXT(result->GetText("reason").Data(), expected);
        CHECK(!result->GetBoolean("downloaded"));
        CHECK_INTEGER(fake.EmulatorCalls().Count(), !hasFile && String(expected) == "tlsTransferInterrupted" ? 3 : 1);
    }
}

}  // namespace

TEST_CASE(ImageTransferRecoversInEmptyStore) {
    CheckImageFailure("TransferRecovers", "Download failed: SSL routines::decryption failed or bad record mac\n"
        "Failed to open zip file: example.zip", "tlsTransferInterrupted", false, true);
}

TEST_CASE(ImageTransferPreservesPrimaryFailure) {
    CheckImageFailure("TransferFails", "SSL routines::bad record mac\ncan not unzip file", "tlsTransferInterrupted", false, false);
}

TEST_CASE(ImageTransferNeverReplaysForceOverImage) {
    CheckImageFailure("TransferExisting", "SSL routines::bad record mac", "tlsTransferInterrupted", true, false);
}

TEST_CASE(ImageTransferNeverRetriesCertificateErrors) {
    CheckImageFailure("TransferCertificate", "certificate verify failed\nbad record mac", "certificateVerificationFailed", false, false);
}

TEST_CASE(ImageTransferSeparatesExtractionErrors) {
    CheckImageFailure("TransferArchive", "Failed to open zip file: file.zip", "imageExtractionFailed", false, false);
}

TEST_CASE(EmulatorImageInstallTool) {
    FakeDeveco fake("EmulatorImageInstallTool");
    REQUIRE(fake.IsReady());
    JobManager jobs;

    const ToolResult unconfirmedResult = CallTool(
        CreateEmulatorImageInstallTool(),
        "{\"deviceType\":\"2in1\",\"osVersion\":\"HarmonyOS 7.0.0(26.0.1)\"}",
        &fake.Settings(),
        &jobs);
    CHECK(unconfirmedResult.IsError());
    CHECK(TextOf(unconfirmedResult).Contains(String("confirm=true")));

    JsonValue rules = JsonValue::NewArray();
    AddRule(rules, "-install", "", 0);
    AddRule(rules, "-imageList", "[]", 0);
    fake.SetEmulatorRules(rules.Serialize().Data());
    const ToolResult failedResult = CallTool(
        CreateEmulatorImageInstallTool(),
        "{\"deviceType\":\"2in1\",\"osVersion\":\"HarmonyOS 7.0.0(26.0.1)\",\"confirm\":true,\"waitSeconds\":20}",
        &fake.Settings(),
        &jobs);
    CHECK(failedResult.IsError());
    const JsonValue failedData = DataOf(failedResult);
    CHECK_TEXT(failedData.GetText("state").Data(), "failed");
    const JsonValue* failedOutcome = failedData.Find(String("result"));
    REQUIRE(failedOutcome != nullptr);
    CHECK(failedOutcome->GetText("problem").StartsWith(String("The emulator program ended without a download")));

    JsonValue downloadRules = JsonValue::NewArray();
    AddRule(downloadRules, "-install", "", 0);
    AddRule(downloadRules, "-imageList", oneImage, 0);
    fake.SetEmulatorRules(downloadRules.Serialize().Data());
    const ToolResult succeededResult = CallTool(
        CreateEmulatorImageInstallTool(),
        "{\"deviceType\":\"2in1\",\"osVersion\":\"HarmonyOS 7.0.0(26.0.1)\",\"confirm\":true,\"waitSeconds\":20}",
        &fake.Settings(),
        &jobs);
    REQUIRE(!succeededResult.IsError());
    CHECK_TEXT(DataOf(succeededResult).GetText("state").Data(), "succeeded");
}

}  // namespace HarmonyMcp
