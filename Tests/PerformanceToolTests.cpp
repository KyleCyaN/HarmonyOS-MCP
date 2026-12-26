#include "TestFramework.h"

#include "Adapters/PerformanceReport.h"
#include "Core/Json.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/PerformanceTool.h"

namespace HarmonyMcp {

namespace {

// One block of SP_daemon output: one measurement.
String MakePerfBlock(const char* cpuValue, const char* framesValue, const char* memoryValue) {
    String text;
    text.Append("order:0 ChildProcCpuLoad=0.000000|\n");
    text.Append("order:7 ProcCpuUsage=");
    text.Append(cpuValue);
    text.Append("\n");
    text.Append("order:8 ProcId=2002\n");
    text.Append("order:12 arktsHeapPss=100\n");
    text.Append("order:46 fps=");
    text.Append(framesValue);
    text.Append("\n");
    text.Append("order:47 fpsJitters=\n");
    text.Append("order:50 gpuPss=1\n");
    text.Append("order:51 graphicPss=2\n");
    text.Append("order:57 memAvailable=2641620\n");
    text.Append("order:59 memTotal=4025328\n");
    text.Append("order:63 pss=");
    text.Append(memoryValue);
    text.Append("\n");
    text.Append("order:64 refreshrate=60\n");
    text.Append("\n");
    return text;
}

JsonValue MakeRule(const char* match, const String& output) {
    JsonValue rule = JsonValue::NewObject();
    rule.SetText(String("match"), String(match));
    rule.SetText(String("output"), output);
    return rule;
}

String MakeRules(const Array<JsonValue>& rules) {
    JsonValue list = JsonValue::NewArray();
    for (size_t i = 0; i < rules.Count(); ++i) {
        list.Push(rules[i]);
    }
    return list.Serialize();
}

Array<JsonValue> BaseRules() {
    Array<JsonValue> rules;
    rules.Push(MakeRule("list targets", String("127.0.0.1:5555\t\tTCP\tConnected\tlocalhost\thdc\n")));
    return rules;
}

bool IsNear(double actual, double expected, double tolerance) {
    const double difference = actual > expected ? actual - expected : expected - actual;
    return difference < tolerance;
}

bool AnyCallContains(const JsonValue& calls, const char* text) {
    for (size_t i = 0; i < calls.Count(); ++i) {
        if (CallLine(calls, i).Contains(String(text))) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE(PerfDecimal) {
    double value = 0.0;
    CHECK(ParseDecimal(String("0.125000"), value));
    CHECK(IsNear(value, 0.125, 0.000001));
    CHECK(ParseDecimal(String("-3"), value));
    CHECK(IsNear(value, -3.0, 0.000001));

    double invalid = 0.0;
    CHECK(!ParseDecimal(String(""), invalid));
    CHECK(!ParseDecimal(String("1.2.3"), invalid));
    CHECK(!ParseDecimal(String("x"), invalid));
    CHECK(!ParseDecimal(String("."), invalid));
}

TEST_CASE(PerfParse) {
    const String output = MakePerfBlock("0.000000", "0", "1000") + MakePerfBlock("12.345000", "58", "1500");
    const Array<PerformanceSample> samples = ParsePerformanceOutput(output);
    REQUIRE(samples.Count() == 2);
    CHECK(IsNear(samples[1].cpuPercent, 12.345, 0.000001));
    CHECK_INTEGER(samples[1].graphicKilobytes, 3);
    CHECK_INTEGER(samples[1].processId, 2002);

    const JsonValue report = PerformanceToJson(samples);
    CHECK_INTEGER(report.GetInteger(String("sampleCount"), 0), 2);
    const JsonValue* cpu = report.Find(String("cpuPercent"));
    REQUIRE(cpu != nullptr);
    const JsonValue* cpuAverage = cpu->Find(String("average"));
    REQUIRE(cpuAverage != nullptr);
    CHECK(IsNear(cpuAverage->AsDouble(0.0), 12.35, 0.001));
    const JsonValue* frames = report.Find(String("framesPerSecond"));
    REQUIRE(frames != nullptr);
    CHECK_INTEGER(frames->GetInteger(String("average"), 0), 58);
    const JsonValue* memory = report.Find(String("memory"));
    REQUIRE(memory != nullptr);
    CHECK_INTEGER(memory->GetInteger(String("totalKilobytes"), 0), 1500);
    CHECK_INTEGER(memory->GetInteger(String("growthKilobytes"), 0), 500);
}

TEST_CASE(PerfTool) {
    FakeDeveco fake("PerfTool");
    REQUIRE(fake.IsReady());
    Array<JsonValue> rules = BaseRules();
    rules.Push(MakeRule("pidof", String("2002\n")));
    rules.Push(MakeRule("SP_daemon", MakePerfBlock("0.000000", "0", "1000") + MakePerfBlock("12.345000", "58", "1500")));
    fake.SetHdcRules(MakeRules(rules).Data());
    const ToolResult result = CallTool(
        CreatePerfSnapshotTool(), "{\"app\":\"com.example.demo\",\"seconds\":3}", &fake.Settings(), nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger("processId"), 2002);
    CHECK(data.GetBoolean("sampleProcessVerified"));
    CHECK_INTEGER(data.GetInteger(String("sampleCount"), 0), 2);
    CHECK(data.Find(String("hint")) == nullptr);
    CHECK(AnyCallContains(fake.HdcCalls(), "SP_daemon -N 3 -PKG com.example.demo -c -f -r"));
}

TEST_CASE(PerfNoFramesHintIgnoresWarmup) {
    FakeDeveco fake("PerfWarmupOnly");
    REQUIRE(fake.IsReady());
    Array<JsonValue> rules = BaseRules();
    rules.Push(MakeRule("pidof", "2002\n"));
    const String idle = MakePerfBlock("0", "0", "1000");
    rules.Push(MakeRule("SP_daemon", MakePerfBlock("0", "60", "1000") + idle + idle));
    fake.SetHdcRules(MakeRules(rules).Data());
    const ToolResult result = CallTool(CreatePerfSnapshotTool(), R"({"app":"com.example.demo","seconds":3})", &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* frames = data.Find("framesPerSecond");
    REQUIRE(frames != nullptr);
    CHECK_INTEGER(frames->GetInteger("maximum", -1), 0);
    CHECK(data.GetText("hint").Contains("No frame"));
}

TEST_CASE(PerfRejectsForeignChangedOrInvalidProcess) {
    const String first = MakePerfBlock("1", "0", "1000");
    const String other = first.Replace("ProcId=2002", "ProcId=3003");
    const String invalid = first.Replace("ProcId=2002", "ProcId=bad");
    const char* const arguments = R"({"app":"com.example.demo","seconds":3})";
    FakeDeveco fake("PerfMismatch");
    REQUIRE(fake.IsReady());
    for (int attempt = 0; attempt < 3; ++attempt) {
        Array<JsonValue> rules = BaseRules();
        rules.Push(MakeRule("pidof", attempt == 0 ? "77\n" : "2002 3003\n"));
        rules.Push(MakeRule("SP_daemon", attempt == 0 ? first : (attempt == 1 ? first + other : invalid)));
        fake.SetHdcRules(MakeRules(rules).Data());
        const ToolResult result = CallTool(CreatePerfSnapshotTool(), arguments, &fake.Settings(), nullptr);
        CHECK(result.IsError());
        CHECK(TextOf(result).Contains("process"));
    }
    const JsonValue report = PerformanceToJson(ParsePerformanceOutput(first + other));
    REQUIRE(report.Find("memory") != nullptr);
    CHECK(report.Find("memory")->Find("growthKilobytes") == nullptr);
}

TEST_CASE(PerfVerifiesProcessAfterSamplingAndDisclosesMissingPid) {
    const String block = MakePerfBlock("1", "0", "1000");
    const String missing = block.Replace("order:8 ProcId=2002\n", "");
    for (int attempt = 0; attempt < 3; ++attempt) {
        FakeDeveco fake(attempt == 0 ? "PerfStableMissing" : (attempt == 1 ? "PerfChangedMissing" : "PerfChanged"));
        REQUIRE(fake.IsReady());
        Array<JsonValue> rules = BaseRules();
        rules.Push(MakeRule("pidof", "2002\n"));
        rules.Last().SetInteger("uses", 1);
        rules.Push(MakeRule("pidof", attempt == 0 ? "2002\n" : "3003\n"));
        rules.Push(MakeRule("SP_daemon", attempt == 2 ? block : missing + missing));
        fake.SetHdcRules(MakeRules(rules).Data());
        const ToolResult result = CallTool(CreatePerfSnapshotTool(), R"({"app":"com.example.demo"})", &fake.Settings(), nullptr);
        if (attempt != 0) {
            CHECK(result.IsError());
            continue;
        }
        REQUIRE(!result.IsError());
        const JsonValue data = DataOf(result);
        CHECK(!data.GetBoolean("sampleProcessVerified", true));
        CHECK(!data.GetText("processWarning").IsEmpty());
        REQUIRE(data.Find("memory") != nullptr);
        CHECK(data.Find("memory")->Find("growthKilobytes") == nullptr);
    }
}

TEST_CASE(PerfNotRunning) {
    FakeDeveco fake("PerfNotRunning");
    REQUIRE(fake.IsReady());
    Array<JsonValue> rules = BaseRules();
    rules.Push(MakeRule("pidof", String()));
    fake.SetHdcRules(MakeRules(rules).Data());
    const ToolResult result = CallTool(
        CreatePerfSnapshotTool(), "{\"app\":\"com.example.demo\",\"seconds\":3}", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The app com.example.demo is not running. Start it with app_launch.");
}

TEST_CASE(PerfNoData) {
    FakeDeveco fake("PerfNoData");
    REQUIRE(fake.IsReady());
    Array<JsonValue> rules = BaseRules();
    rules.Push(MakeRule("pidof", String("77\n")));
    rules.Push(MakeRule("SP_daemon", String("error text\n")));
    fake.SetHdcRules(MakeRules(rules).Data());
    const ToolResult result = CallTool(
        CreatePerfSnapshotTool(), "{\"app\":\"com.example.demo\",\"seconds\":3}", &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The device could not measure the app: error text");
}

}  // namespace HarmonyMcp
