#include "Tools/PerformanceTool.h"

#include "Adapters/AppClient.h"
#include "Adapters/HdcClient.h"
#include "Adapters/PerformanceReport.h"
#include "App/Configuration.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const perfSnapshotSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name.\"},"
    "\"seconds\":{\"type\":\"integer\",\"minimum\":2,\"maximum\":40,\"description\":\"Default 5.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"required\":[\"app\"],\"additionalProperties\":false}";

bool HasProcess(const Array<int64_t>& ids, int64_t pid) {
    for (int64_t id : ids) {
        if (id == pid) {
            return true;
        }
    }
    return false;
}

class PerfSnapshotTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "perf_snapshot",
            "Measure an app",
            "Measures processor load, frames per second and memory of a running app for some seconds. "
            "Frames are counted only while the screen changes, so scroll or animate during the measurement. The computer emulator reports no frames.",
            perfSnapshotSchemaText);
        description.readOnly = true;
        description.idempotent = false;
        description.openWorld = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String app = arguments.GetText(String("app"));
        if (!IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        const int64_t seconds = arguments.GetInteger(String("seconds"), 5);
        HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        const AppClient apps(client, serial);
        Array<int64_t> processIds;
        if (!apps.FindProcesses(app, processIds, problem)) {
            return ToolResult::Failure(problem);
        }
        if (processIds.IsEmpty()) {
            return ToolResult::Failure(String("The app ") + app + String(" is not running. Start it with app_launch."));
        }
        const String command = String::Format("SP_daemon -N %d -PKG ", static_cast<int>(seconds))
            + app + String(" -c -f -r");
        const HdcOutcome outcome = client.Shell(serial, command, static_cast<uint32_t>((seconds + 30) * 1000));
        if (!outcome.succeeded) {
            return ToolResult::Failure(outcome.problem);
        }
        const Array<PerformanceSample> samples = ParsePerformanceOutput(outcome.output);
        if (samples.IsEmpty()) {
            return ToolResult::Failure(String("The device could not measure the app: ") + LimitText(outcome.output.Trim(), 500));
        }
        int64_t sampledPid = -1;
        bool missingPid = false;
        for (const PerformanceSample& sample : samples) {
            if (sample.processId == -1) {
                missingPid = true;
                continue;
            }
            if (sample.processId <= 0 || !HasProcess(processIds, sample.processId)) {
                return ToolResult::Failure("A performance sample does not match a running process of the requested app.");
            }
            if (sampledPid > 0 && sampledPid != sample.processId) {
                return ToolResult::Failure("The sampled process changed during measurement. Retry with a stable app process.");
            }
            sampledPid = sample.processId;
        }
        Array<int64_t> after;
        if (!apps.FindProcesses(app, after, problem)) {
            return ToolResult::Failure(problem);
        }
        if (missingPid) {
            if (processIds.Count() != 1 || processIds[0] <= 0 || after.Count() != 1 || after[0] != processIds[0]) {
                return ToolResult::Failure("The device omitted sample process IDs and the app has no single stable process.");
            }
            sampledPid = processIds[0];
        } else if (!HasProcess(after, sampledPid)) {
            return ToolResult::Failure("The sampled process stopped or changed during measurement.");
        }
        const JsonValue report = PerformanceToJson(samples);
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("app"), app);
        data.SetInteger("processId", sampledPid);
        data.SetBoolean("sampleProcessVerified", !missingPid);
        if (missingPid) {
            data.SetText("processWarning", "Some samples lack process IDs. Only the same single app process was observed before and after sampling.");
        }
        data.SetInteger(String("seconds"), seconds);
        for (size_t i = 0; i < report.Count(); ++i) {
            const JsonMember& member = report.MemberAt(i);
            if (member.name == String("device")) {
                data.Set(String("deviceMemory"), member.value);
            } else {
                data.Set(member.name, member.value);
            }
        }
        const JsonValue* frames = report.Find("framesPerSecond");
        if (frames == nullptr || frames->GetInteger("maximum", 0) <= 0) {
            data.SetText(String("hint"), String("No frame was reported. Scroll or animate during the measurement. The computer emulator never reports frames, so measure them on a real device."));
        }
        return ToolResult::SuccessWithData(data);
    }
};

}  // namespace

OwnedPointer<Tool> CreatePerfSnapshotTool() {
    return OwnedPointer<Tool>(new PerfSnapshotTool());
}

}  // namespace HarmonyMcp
