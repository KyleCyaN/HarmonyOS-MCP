#include "Tools/DeviceTransferTools.h"

#include "Adapters/HdcClient.h"
#include "App/Configuration.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const deviceFileSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"action\":{\"type\":\"string\",\"enum\":[\"push\",\"pull\"],\"description\":\"push copies to the device, pull copies from the device.\"},"
    "\"localPath\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Absolute Windows path inside of an allowed project directory.\"},"
    "\"devicePath\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":1024,\"description\":\"Absolute path on the device, for example /data/local/tmp/a.txt.\"},"
    "\"overwrite\":{\"type\":\"boolean\",\"description\":\"Only for pull: replace existing local files. Default false.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"required\":[\"action\",\"localPath\",\"devicePath\"],"
    "\"additionalProperties\":false}";

const char* const deviceForwardSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"action\":{\"type\":\"string\",\"enum\":[\"list\",\"add\",\"remove\"]},"
    "\"direction\":{\"type\":\"string\",\"enum\":[\"forward\",\"reverse\"],\"description\":\"forward: a port of this computer leads to the device. reverse: a port of the device leads to this computer. Default forward.\"},"
    "\"hostPort\":{\"type\":\"integer\",\"minimum\":1024,\"maximum\":65535,\"description\":\"Port on this computer.\"},"
    "\"devicePort\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":65535,\"description\":\"Port on the device.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"required\":[\"action\"],"
    "\"additionalProperties\":false}";

const char* const deviceShellSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"command\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":8192},"
    "\"timeoutSeconds\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":300,\"description\":\"Default 30.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"required\":[\"command\"],"
    "\"additionalProperties\":false}";

constexpr uint32_t fileTimeoutMilliseconds = 300000;
constexpr uint32_t forwardTimeoutMilliseconds = 15000;
constexpr int64_t defaultShellTimeoutSeconds = 30;
constexpr size_t shellOutputMaximumBytes = 100000;

const char* const exitMarker = "harmonyMcpExit=";

ToolResult FailureWithConfiguration() {
    return ToolResult::Failure(String("The configuration is not available."));
}

bool HasControlByte(const String& text) {
    const size_t length = text.Length();
    for (size_t i = 0; i < length; ++i) {
        if (static_cast<unsigned char>(text[i]) < 0x20) {
            return true;
        }
    }
    return false;
}

String MakeNodeText(int64_t port) {
    return String::Format("tcp:%d", static_cast<int>(port));
}

ToolDescription MakeDeviceFileDescription() {
    return MakeToolDescription(
        "device_file",
        "Copy files",
        "Copies a file or directory between this computer and a device.",
        deviceFileSchemaText);
}

ToolDescription MakeDeviceForwardDescription() {
    return MakeToolDescription(
        "device_forward",
        "Forward ports",
        "Lists, adds or removes TCP port forwarding between this computer and a device.",
        deviceForwardSchemaText);
}

ToolDescription MakeDeviceShellDescription() {
    return MakeToolDescription(
        "device_shell",
        "Run a shell command",
        "Runs a command in the shell of the device. It is turned off until the user sets allowDeviceShell in the configuration file.",
        deviceShellSchemaText);
}

class DeviceFileTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeDeviceFileDescription();
        description.destructive = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return FailureWithConfiguration();
        }
        const String action = arguments.GetText(String("action"));
        const String localPath = arguments.GetText(String("localPath"));
        const String devicePath = arguments.GetText(String("devicePath"));
        const bool overwrite = arguments.GetBoolean(String("overwrite"), false);
        if (!devicePath.StartsWith(String("/")) || HasControlByte(devicePath)) {
            return ToolResult::Failure(String("devicePath must be an absolute path on the device."));
        }
        String resolvedPath;
        String problem;
        if (action == String("push")) {
            if (!context.configuration->CheckReadPath(localPath, resolvedPath, problem)) {
                return ToolResult::Failure(problem);
            }
            if (!FileExists(resolvedPath) && !DirectoryExists(resolvedPath)) {
                return ToolResult::Failure(String("The local file does not exist: ") + resolvedPath);
            }
        } else {
            if (FileNameOf(devicePath).IsEmpty()) {
                return ToolResult::Failure(String("devicePath must name a file or a directory."));
            }
            if (!context.configuration->CheckWritePath(localPath, resolvedPath, problem)) {
                return ToolResult::Failure(problem);
            }
        }

        const HdcClient client(*context.configuration, context.cancellation);
        String serial;
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }

        String resultLocalPath = resolvedPath;
        HdcOutcome outcome;
        if (action == String("push")) {
            outcome = client.SendPath(serial, resolvedPath, devicePath, fileTimeoutMilliseconds);
        } else {
            String target = resolvedPath;
            if (DirectoryExists(resolvedPath)) {
                const String fileName = FileNameOf(devicePath);
                if (fileName == String(".") || fileName == String("..")) {
                    return ToolResult::Failure(String("devicePath must name a file or a directory."));
                }
                if (!context.configuration->CheckWritePath(JoinPath(resolvedPath, fileName), target, problem)) {
                    return ToolResult::Failure(problem);
                }
            }
            if ((FileExists(target) || DirectoryExists(target)) && !overwrite) {
                return ToolResult::Failure(String("The local path exists already; set overwrite to replace it: ") + target);
            }
            uint32_t systemError = 0;
            if (!CreateDirectories(ParentOf(target), systemError)) {
                return ToolResult::Failure(String("The local directory could not be created: ") + DescribeSystemError(systemError));
            }
            outcome = client.ReceivePath(serial, devicePath, target, fileTimeoutMilliseconds);
            resultLocalPath = target;
        }
        if (!outcome.succeeded) {
            return ToolResult::Failure(outcome.problem);
        }
        const String detail = outcome.output.Trim();
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("action"), action);
        data.SetText(String("localPath"), resultLocalPath);
        data.SetText(String("devicePath"), devicePath);
        data.SetText(String("detail"), detail);
        return ToolResult::SuccessWithData(data);
    }
};

class DeviceForwardTool : public Tool {
public:
    ToolDescription Describe() const override {
        return MakeDeviceForwardDescription();
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return FailureWithConfiguration();
        }
        const String action = arguments.GetText(String("action"));
        const bool listAction = action == String("list");
        const bool addAction = action == String("add");
        if (!listAction && !addAction && action != String("remove")) {
            return ToolResult::Failure(String::Format("Unknown action: %s. Use list, add or remove.", action.Data()));
        }
        const JsonValue* hostPortNode = arguments.Find(String("hostPort"));
        const JsonValue* devicePortNode = arguments.Find(String("devicePort"));
        if (!listAction && (hostPortNode == nullptr || devicePortNode == nullptr)) {
            return ToolResult::Failure(String("hostPort and devicePort are required for the action ") + action + ".");
        }
        String direction = arguments.GetText(String("direction"));
        if (direction.IsEmpty()) {
            direction = String("forward");
        }
        if (direction != String("forward") && direction != String("reverse")) {
            return ToolResult::Failure(String::Format("Unknown direction: %s. Use forward or reverse.", direction.Data()));
        }
        const bool reverse = direction == String("reverse");
        String hostNode;
        String deviceNode;
        if (!listAction) {
            hostNode = MakeNodeText(hostPortNode->AsInteger(0));
            deviceNode = MakeNodeText(devicePortNode->AsInteger(0));
        }

        const HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }

        if (listAction) {
            Array<String> hdcArguments;
            hdcArguments.Push(String("fport"));
            hdcArguments.Push(String("ls"));
            const HdcOutcome outcome = client.RunOn(serial, hdcArguments, forwardTimeoutMilliseconds);
            if (!outcome.succeeded) {
                return ToolResult::Failure(outcome.problem);
            }
            JsonValue rules = JsonValue::NewArray();
            const Array<String> lines = outcome.output.SplitLines();
            for (size_t i = 0; i < lines.Count(); ++i) {
                const Array<String> words = SplitWords(lines[i]);
                if (words.Count() != 4 || words[0] != serial) {
                    continue;
                }
                JsonValue rule = JsonValue::NewObject();
                rule.SetText(String("direction"), words[3] == String("[Reverse]") ? String("reverse") : String("forward"));
                rule.SetText(String("from"), words[1]);
                rule.SetText(String("to"), words[2]);
                rules.Push(Move(rule));
            }
            JsonValue data = JsonValue::NewObject();
            data.SetText(String("device"), serial);
            data.Set(String("rules"), Move(rules));
            return ToolResult::SuccessWithData(data);
        }

        const String firstNode = reverse ? deviceNode : hostNode;
        const String secondNode = reverse ? hostNode : deviceNode;
        Array<String> hdcArguments;
        if (addAction) {
            hdcArguments.Push(reverse ? String("rport") : String("fport"));
            hdcArguments.Push(firstNode);
            hdcArguments.Push(secondNode);
        } else {
            hdcArguments.Push(String("fport"));
            hdcArguments.Push(String("rm"));
            hdcArguments.Push(firstNode);
            hdcArguments.Push(secondNode);
        }
        const HdcOutcome outcome = client.RunOn(serial, hdcArguments, forwardTimeoutMilliseconds);
        if (!outcome.succeeded) {
            return ToolResult::Failure(outcome.problem);
        }
        if (addAction && !outcome.output.Contains(String("result:OK"))) {
            return ToolResult::Failure(String("hdc did not confirm the rule: ") + outcome.output.Trim());
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("direction"), direction);
        data.SetText(String("from"), firstNode);
        data.SetText(String("to"), secondNode);
        data.SetBoolean(String("active"), addAction);
        return ToolResult::SuccessWithData(data);
    }
};

class DeviceShellTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeDeviceShellDescription();
        description.destructive = true;
        description.openWorld = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return FailureWithConfiguration();
        }
        if (!context.configuration->allowDeviceShell) {
            return ToolResult::Failure(String("device_shell is turned off. The user can turn it on by setting allowDeviceShell to true in the configuration file."));
        }
        const String command = arguments.GetText(String("command"));
        const int64_t timeoutSeconds = arguments.GetInteger(String("timeoutSeconds"), defaultShellTimeoutSeconds);

        const HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }

        const String fullCommand = command + String("\necho harmonyMcpExit=$?");
        const HdcOutcome outcome = client.Shell(serial, fullCommand, static_cast<uint32_t>(timeoutSeconds) * 1000);
        if (!outcome.succeeded) {
            return ToolResult::Failure(outcome.problem);
        }

        const Array<String> lines = outcome.output.SplitLines();
        String text;
        bool exitCodeKnown = false;
        int64_t exitCode = 0;
        size_t markerIndex = lines.Count();
        for (size_t i = lines.Count(); i > 0; --i) {
            const size_t index = i - 1;
            if (!lines[index].StartsWith(String(exitMarker))) {
                continue;
            }
            markerIndex = index;
            const String markerText(exitMarker);
            if (lines[index].Substring(markerText.Length()).Trim().ParseInteger(exitCode)) {
                exitCodeKnown = true;
            }
            break;
        }
        if (markerIndex == lines.Count()) {
            text = outcome.output;
        } else {
            for (size_t i = 0; i < markerIndex; ++i) {
                if (i > 0) {
                    text.AppendCharacter('\n');
                }
                text.Append(lines[i]);
            }
        }

        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        if (exitCodeKnown) {
            data.SetInteger(String("exitCode"), exitCode);
        }
        data.SetText(String("output"), LimitText(text, shellOutputMaximumBytes));
        return ToolResult::SuccessWithData(data);
    }
};

}  // namespace

OwnedPointer<Tool> CreateDeviceFileTool() {
    return OwnedPointer<Tool>(new DeviceFileTool());
}

OwnedPointer<Tool> CreateDeviceForwardTool() {
    return OwnedPointer<Tool>(new DeviceForwardTool());
}

OwnedPointer<Tool> CreateDeviceShellTool() {
    return OwnedPointer<Tool>(new DeviceShellTool());
}

}  // namespace HarmonyMcp
