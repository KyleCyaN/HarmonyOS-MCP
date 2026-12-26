#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/DeviceTools.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

// Rule texts carry JSON: a line end is \\n and a tab is \\t so the JSON sees \n and \t.
const char* const connectedDeviceList =
    "[{\"match\":\"list targets\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\n127.0.0.1:5999\\t\\tTCP\\tOffline\\tunknown...\\thdc\\nCOM1\\t\\tUART\\tReady\\tunknown...\\thdc\\n\"},"
    "{\"match\":\"param get const.product.model\",\"output\":\"emulator \\n2in1 \\nOpenHarmony-7.0.0.130 \\n26 \\n\"}]";

const char* const deviceInfoRules =
    "[{\"match\":\"list targets\",\"output\":\"127.0.0.1:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\n\"},"
    "{\"match\":\"param get\",\"output\":\"HUAWEI \\nemulator \\nemulator \\n2in1 \\nemulator 7.0.0.130 \\nOpenHarmony-7.0.0.130 \\n26 \\nx86_64 \\nen-Latn-US \\nGet parameter \\\"persist.global.locale\\\" fail! errNum is:1002!\\n\"},"
    "{\"match\":\"RenderService\",\"output\":\"-- ScreenInfo\\nscreen[0]: id=0, powerStatus=POWER_STATUS_ON, render resolution=3120x2080, physical resolution=3120x2080\\n\"},"
    "{\"match\":\"BatteryService\",\"output\":\"Current time: x\\ncapacity: 87 \\n\"},"
    "{\"match\":\"meminfo\",\"output\":\"MemTotal:        8147948 kB\\nMemFree:         5586172 kB\\nMemAvailable:    6763096 kB\\n\"},"
    "{\"match\":\"df -k\",\"output\":\"Filesystem     1K-blocks   Used Available Use% Mounted on\\n/dev/block/vdd  15952280 974988  14122672   7% /data\\n\"}]";

String MemberText(const JsonValue& object, const char* name) {
    const JsonValue* member = object.Find(String(name));
    if (member == nullptr) {
        return String();
    }
    return member->AsText();
}

}  // namespace

TEST_CASE(DeviceListConnected) {
    FakeDeveco fake("DeviceListConnected");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(connectedDeviceList);
    const ToolResult result = CallTool(CreateDeviceListTool(), "{}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* devices = data.Find(String("devices"));
    REQUIRE(devices != nullptr);
    REQUIRE(devices->Count() == 2);
    const JsonValue& first = devices->ItemAt(0);
    CHECK_TEXT(MemberText(first, "device").Data(), "127.0.0.1:5555");
    CHECK_TEXT(MemberText(first, "model").Data(), "emulator");
    CHECK_TEXT(MemberText(first, "deviceType").Data(), "2in1");
    CHECK_INTEGER(first.GetInteger(String("apiVersion"), -1), 26);
    const JsonValue& second = devices->ItemAt(1);
    CHECK_TEXT(MemberText(second, "state").Data(), "Offline");
    CHECK(second.Find(String("model")) == nullptr);
}

TEST_CASE(DeviceListEmpty) {
    FakeDeveco fake("DeviceListEmpty");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"list targets\",\"output\":\"[Empty]\\n\"}]");
    const ToolResult result = CallTool(CreateDeviceListTool(), "{}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* devices = data.Find(String("devices"));
    REQUIRE(devices != nullptr);
    CHECK_INTEGER(devices->Count(), 0u);
    CHECK(!MemberText(data, "hint").IsEmpty());
}

TEST_CASE(DeviceConnectSucceeds) {
    FakeDeveco fake("DeviceConnectSucceeds");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(
        "[{\"match\":\"tconn\",\"output\":\"Connect OK\\n\"},"
        "{\"match\":\"list targets\",\"output\":\"10.0.0.2:5555\\t\\tTCP\\tConnected\\tlocalhost\\thdc\\n\"}]");
    const ToolResult result = CallTool(CreateDeviceConnectTool(), "{\"address\":\"10.0.0.2:5555\"}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean(String("connected"), false));
    CHECK_TEXT(CallLine(fake.HdcCalls(), 0).Data(), "tconn 10.0.0.2:5555");
}

TEST_CASE(DeviceConnectFails) {
    FakeDeveco fake("DeviceConnectFails");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"tconn\",\"output\":\"[Fail]Connect failed\\n\"}]");
    const ToolResult failedResult = CallTool(CreateDeviceConnectTool(), "{\"address\":\"10.0.0.2:5555\"}", &fake.Settings(), nullptr);
    CHECK(failedResult.IsError());
    CHECK_TEXT(TextOf(failedResult).Data(), "hdc: Connect failed");
    const ToolResult badAddressResult = CallTool(CreateDeviceConnectTool(), "{\"address\":\"nohost\"}", &fake.Settings(), nullptr);
    CHECK(badAddressResult.IsError());
    CHECK_TEXT(TextOf(badAddressResult).Data(), "The address must have the form IP:PORT.");
    const ToolResult missingAddressResult = CallTool(CreateDeviceConnectTool(), "{}", &fake.Settings(), nullptr);
    CHECK(missingAddressResult.IsError());
    CHECK(TextOf(missingAddressResult).StartsWith(String("schema: ")));
}

TEST_CASE(DeviceDisconnect) {
    FakeDeveco fake("DeviceDisconnect");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"tconn\",\"output\":\"Remove OK\\n\"}]");
    const ToolResult result = CallTool(CreateDeviceConnectTool(), "{\"address\":\"10.0.0.2:5555\",\"disconnect\":true}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(!data.GetBoolean(String("connected"), true));
    CHECK_TEXT(CallLine(fake.HdcCalls(), 0).Data(), "tconn 10.0.0.2:5555 -remove");
}

TEST_CASE(DeviceDisconnectRespectsDeviceLock) {
    FakeDeveco fake("DeviceDisconnectRespectsDeviceLock");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([{"match":"tconn","output":"Remove OK\n"}])json");
    SystemLock held(DeviceLockName("10.0.0.2:5555"));
    REQUIRE(held.Lock(0, nullptr) == LockOutcome::Locked);
    JobManager jobs;
    const ToolResult blocked = CallTool(WithBackgroundWait(CreateDeviceConnectTool),
        R"json({"address":"10.0.0.2:5555","disconnect":true})json", &fake.Settings(), &jobs);
    CHECK(blocked.IsError());
    CHECK(TextOf(blocked).Contains("Cannot reserve the device"));
    CHECK(fake.HdcCalls().Count() == 0);
    const ToolResult other = CallTool(WithBackgroundWait(CreateDeviceConnectTool),
        R"json({"address":"10.0.0.3:5555","disconnect":true})json", &fake.Settings(), &jobs);
    CHECK(!other.IsError());
    CHECK_TEXT(CallLine(fake.HdcCalls(), 0).Data(), "tconn 10.0.0.3:5555 -remove");
}

TEST_CASE(DeviceInfoCancelAfterSelection) {
    FakeDeveco fake("DeviceInfoCancelAfterSelection");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(R"json([{"match":"list targets","output":"127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n"},
        {"match":"param get","delayMilliseconds":10000}])json");
    JobManager jobs;
    const ToolResult result = CallTool(WithBackgroundWait(CreateDeviceInfoTool),
        R"json({"waitSeconds":0})json", &fake.Settings(), &jobs);
    const String identifier = DataOf(result).GetText("jobId");
    REQUIRE(!identifier.IsEmpty());
    for (int attempt = 0; attempt < 200 && fake.HdcCalls().Count() < 2; ++attempt) {
        PauseFor(nullptr, 20);
    }
    REQUIRE(CallLine(fake.HdcCalls(), 1).Contains("param get"));
    REQUIRE(jobs.Cancel(identifier));
    REQUIRE(jobs.WaitForFinish(identifier, 3000, nullptr));
    JobSnapshot snapshot;
    REQUIRE(jobs.Snapshot(identifier, snapshot));
    CHECK(snapshot.state == JobState::Cancelled);
    CHECK(fake.HdcCalls().Count() == 2);
}

TEST_CASE(DeviceInfoDetails) {
    FakeDeveco fake("DeviceInfoDetails");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules(deviceInfoRules);
    const ToolResult result = CallTool(CreateDeviceInfoTool(), "{}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(MemberText(data, "brand").Data(), "HUAWEI");
    CHECK_TEXT(MemberText(data, "softwareVersion").Data(), "emulator 7.0.0.130");
    CHECK_TEXT(MemberText(data, "language").Data(), "en-Latn-US");
    CHECK(data.Find(String("locale")) == nullptr);
    const JsonValue* screens = data.Find(String("screens"));
    REQUIRE(screens != nullptr);
    CHECK_TEXT(screens->Serialize().Data(), "[{\"id\":0,\"width\":3120,\"height\":2080}]");
    CHECK_INTEGER(data.GetInteger(String("batteryPercent"), -1), 87);
    CHECK_INTEGER(data.GetInteger(String("memoryTotalMegabytes"), -1), 7956);
    CHECK_INTEGER(data.GetInteger(String("memoryAvailableMegabytes"), -1), 6604);
    CHECK_INTEGER(data.GetInteger(String("storageTotalMegabytes"), -1), 15578);
    CHECK_INTEGER(data.GetInteger(String("storageFreeMegabytes"), -1), 13791);
}

TEST_CASE(DeviceInfoNoDevice) {
    FakeDeveco fake("DeviceInfoNoDevice");
    REQUIRE(fake.IsReady());
    fake.SetHdcRules("[{\"match\":\"list targets\",\"output\":\"[Empty]\\n\"}]");
    const ToolResult result = CallTool(CreateDeviceInfoTool(), "{}", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("No device is connected.")));
}

}  // namespace HarmonyMcp
