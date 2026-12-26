#include "Tools/DeviceTools.h"

#include "Adapters/HdcClient.h"
#include "App/Configuration.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const size_t maximumShellArgumentBytes = 128;

// Reads shell parameters in one call; empty items are parameters that could not be read.
Array<String> ReadParameters(const HdcClient& client, const String& serial, const Array<String>& names) {
    String command;
    for (size_t i = 0; i < names.Count(); ++i) {
        if (i > 0) {
            command.Append("; ");
        }
        command.Append("param get ");
        command.Append(names[i]);
    }
    const HdcOutcome outcome = client.Shell(serial, command, 15000);
    const Array<String> lines = outcome.output.SplitLines();
    Array<String> values;
    values.Reserve(names.Count());
    for (size_t i = 0; i < names.Count(); ++i) {
        String value;
        if (outcome.succeeded && i < lines.Count()) {
            const String line = lines[i].Trim();
            if (!line.StartsWith(String("Get parameter \""))) {
                value = line;
            }
        }
        values.Push(Move(value));
    }
    return values;
}

void SetWhenPresent(JsonValue& object, const char* name, const String& value) {
    if (!value.IsEmpty()) {
        object.SetText(String(name), value);
    }
}

void SetKilobytes(JsonValue& object, const char* name, const String& value) {
    int64_t number = 0;
    if (value.ParseInteger(number)) {
        object.SetInteger(String(name), number / 1024);
    }
}

void SetWhenInteger(JsonValue& object, const char* name, const String& value) {
    int64_t number = 0;
    if (value.ParseInteger(number)) {
        object.SetInteger(String(name), number);
    }
}

// Every shell section below leaves its members out when the command fails.
void AddScreens(JsonValue& object, const HdcClient& client, const String& serial) {
    const HdcOutcome outcome = client.Shell(serial, String("hidumper -s RenderService -a screen"), 15000);
    if (!outcome.succeeded) {
        return;
    }
    const size_t resolutionLabelEnd = String("render resolution=").Length();
    const size_t idLabelEnd = String("id=").Length();
    JsonValue screens = JsonValue::NewArray();
    const Array<String> lines = outcome.output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        const size_t resolutionLabel = line.IndexOf(String("render resolution="));
        if (!line.StartsWith(String("screen[")) || resolutionLabel == String::notFound) {
            continue;
        }
        const size_t resolutionStart = resolutionLabel + resolutionLabelEnd;
        const size_t resolutionEnd = line.IndexOf(String(","), resolutionStart);
        const String resolutionText = resolutionEnd == String::notFound
            ? line.Substring(resolutionStart)
            : line.Substring(resolutionStart, resolutionEnd - resolutionStart);
        const size_t separator = resolutionText.IndexOf(String("x"));
        int64_t width = 0;
        int64_t height = 0;
        if (separator == String::notFound
            || !resolutionText.Substring(0, separator).ParseInteger(width)
            || !resolutionText.Substring(separator + 1).ParseInteger(height)) {
            continue;
        }
        int64_t screenId = 0;
        const size_t idStart = line.IndexOf(String("id="));
        if (idStart != String::notFound) {
            const size_t idTextStart = idStart + idLabelEnd;
            const size_t idEnd = line.IndexOf(String(","), idTextStart);
            const String idText = idEnd == String::notFound
                ? line.Substring(idTextStart)
                : line.Substring(idTextStart, idEnd - idTextStart);
            (void)idText.ParseInteger(screenId);
        }
        JsonValue screen = JsonValue::NewObject();
        screen.SetInteger(String("id"), screenId);
        screen.SetInteger(String("width"), width);
        screen.SetInteger(String("height"), height);
        screens.Push(Move(screen));
    }
    if (screens.Count() > 0) {
        object.Set(String("screens"), Move(screens));
    }
}

void AddBattery(JsonValue& object, const HdcClient& client, const String& serial) {
    const HdcOutcome outcome = client.Shell(serial, String("hidumper -s BatteryService -a -i"), 15000);
    if (!outcome.succeeded) {
        return;
    }
    const Array<String> lines = outcome.output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (!line.StartsWith(String("capacity:"))) {
            continue;
        }
        int64_t percent = 0;
        if (line.Substring(String("capacity:").Length()).Trim().ParseInteger(percent)) {
            object.SetInteger(String("batteryPercent"), percent);
        }
        return;
    }
}

void AddMemory(JsonValue& object, const HdcClient& client, const String& serial) {
    const HdcOutcome outcome = client.Shell(serial, String("cat /proc/meminfo"), 15000);
    if (!outcome.succeeded) {
        return;
    }
    const Array<String> lines = outcome.output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const Array<String> words = SplitWords(lines[i]);
        if (words.Count() < 2) {
            continue;
        }
        if (words[0] == String("MemTotal:")) {
            SetKilobytes(object, "memoryTotalMegabytes", words[1]);
        } else if (words[0] == String("MemAvailable:")) {
            SetKilobytes(object, "memoryAvailableMegabytes", words[1]);
        }
    }
}

void AddStorage(JsonValue& object, const HdcClient& client, const String& serial) {
    const HdcOutcome outcome = client.Shell(serial, String("df -k /data"), 15000);
    if (!outcome.succeeded) {
        return;
    }
    const Array<String> lines = outcome.output.SplitLines();
    String lastLine;
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (!line.IsEmpty()) {
            lastLine = line;
        }
    }
    const Array<String> words = SplitWords(lastLine);
    if (words.Count() < 6) {
        return;
    }
    SetKilobytes(object, "storageTotalMegabytes", words[1]);
    SetKilobytes(object, "storageFreeMegabytes", words[3]);
}

class DeviceListTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "device_list",
            "List devices",
            "Lists the HarmonyOS devices and emulators that hdc knows, with model, type and system version of the connected ones.",
            "{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}");
        description.readOnly = true;
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        (void)arguments;
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const HdcClient client(*context.configuration, context.cancellation);
        Array<DeviceEntry> entries;
        String problem;
        if (!client.ListDevices(entries, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue devices = JsonValue::NewArray();
        for (size_t i = 0; i < entries.Count(); ++i) {
            const DeviceEntry& entry = entries[i];
            if (entry.transport == String("UART")) {
                continue;
            }
            JsonValue object = JsonValue::NewObject();
            object.SetText(String("device"), entry.serial);
            object.SetText(String("transport"), entry.transport);
            object.SetText(String("state"), entry.state);
            if (entry.state == String("Connected")) {
                Array<String> names;
                names.Push(String("const.product.model"));
                names.Push(String("const.product.devicetype"));
                names.Push(String("const.ohos.fullname"));
                names.Push(String("const.ohos.apiversion"));
                const Array<String> values = ReadParameters(client, entry.serial, names);
                if (context.cancellation && context.cancellation->IsSignaled()) {
                    return ToolResult::Failure("The operation was cancelled.");
                }
                SetWhenPresent(object, "model", values[0]);
                SetWhenPresent(object, "deviceType", values[1]);
                SetWhenPresent(object, "systemVersion", values[2]);
                SetWhenInteger(object, "apiVersion", values[3]);
            }
            devices.Push(Move(object));
        }
        JsonValue data = JsonValue::NewObject();
        if (devices.Count() == 0) {
            data.SetText(String("hint"), String("No device is connected. Start an emulator with emulator_start or connect a device with device_connect."));
        }
        data.Set(String("devices"), Move(devices));
        return ToolResult::SuccessWithData(data);
    }
};

class DeviceConnectTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "device_connect",
            "Connect a device",
            "Connects or disconnects a device by network address. USB devices and emulators appear by themselves.",
            "{\"type\":\"object\",\"properties\":{"
            "\"address\":{\"type\":\"string\",\"minLength\":3,\"maxLength\":128,\"description\":\"Address and port, for example 192.168.1.20:5555.\"},"
            "\"disconnect\":{\"type\":\"boolean\",\"description\":\"true removes the connection. Default false.\"}"
            "},\"required\":[\"address\"],\"additionalProperties\":false}");
        description.destructive = true; // A disconnect can interrupt a live connection.
        description.idempotent = true;
        description.openWorld = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String address = arguments.GetText(String("address"));
        if (!IsValidSerial(address) || !address.Contains(String(":")) || address.Length() > maximumShellArgumentBytes) {
            return ToolResult::Failure(String("The address must have the form IP:PORT."));
        }
        SystemLock connection(DeviceLockName(address));
        if (connection.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the device. Check running jobs.");
        }
        const bool disconnect = arguments.GetBoolean(String("disconnect"), false);
        const HdcClient client(*context.configuration, context.cancellation);
        Array<String> hdcArguments;
        hdcArguments.Push(String("tconn"));
        hdcArguments.Push(address);
        if (disconnect) {
            hdcArguments.Push(String("-remove"));
        }
        const HdcOutcome outcome = client.Run(hdcArguments, 20000);
        if (!outcome.succeeded) {
            return ToolResult::Failure(outcome.problem);
        }
        if (disconnect) {
            JsonValue data = JsonValue::NewObject();
            data.SetText(String("device"), address);
            data.SetBoolean(String("connected"), false);
            return ToolResult::SuccessWithData(data);
        }
        for (int attempt = 0; attempt < 5; ++attempt) {
            Array<DeviceEntry> entries;
            String problem;
            if (!client.ListDevices(entries, problem)) {
                return ToolResult::Failure(problem);
            }
            for (size_t i = 0; i < entries.Count(); ++i) {
                if (entries[i].serial == address && entries[i].state == String("Connected")) {
                    JsonValue data = JsonValue::NewObject();
                    data.SetText(String("device"), address);
                    data.SetBoolean(String("connected"), true);
                    return ToolResult::SuccessWithData(data);
                }
            }
            if (attempt < 4 && !PauseFor(context.cancellation, 500)) {
                return ToolResult::Failure(String("The operation was cancelled."));
            }
        }
        return ToolResult::Failure(String("The device ") + address + " answered but is not ready. If it shows a question about debugging, the user must allow it there.");
    }
};

class DeviceInfoTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "device_info",
            "Device details",
            "Shows model, system version, language, screens, battery, memory and storage of a connected device.",
            "{\"type\":\"object\",\"properties\":{"
            "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"additionalProperties\":false}");
        description.readOnly = true;
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        String serial;
        String problem;
        HdcClient client(*context.configuration, context.cancellation);
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue object = JsonValue::NewObject();
        object.SetText(String("device"), serial);
        Array<String> names;
        names.Push(String("const.product.brand"));
        names.Push(String("const.product.model"));
        names.Push(String("const.product.name"));
        names.Push(String("const.product.devicetype"));
        names.Push(String("const.product.software.version"));
        names.Push(String("const.ohos.fullname"));
        names.Push(String("const.ohos.apiversion"));
        names.Push(String("const.product.cpu.abilist"));
        names.Push(String("persist.global.language"));
        names.Push(String("persist.global.locale"));
        const Array<String> values = ReadParameters(client, serial, names);
        SetWhenPresent(object, "brand", values[0]);
        SetWhenPresent(object, "model", values[1]);
        SetWhenPresent(object, "name", values[2]);
        SetWhenPresent(object, "deviceType", values[3]);
        SetWhenPresent(object, "softwareVersion", values[4]);
        SetWhenPresent(object, "systemVersion", values[5]);
        SetWhenInteger(object, "apiVersion", values[6]);
        SetWhenPresent(object, "architectures", values[7]);
        SetWhenPresent(object, "language", values[8]);
        SetWhenPresent(object, "locale", values[9]);
        // Optional fields may be unavailable, but a cancelled query is never a complete result.
        using Query = void (*)(JsonValue&, const HdcClient&, const String&);
        const Query queries[] = {AddScreens, AddBattery, AddMemory, AddStorage};
        for (const Query query : queries) {
            if (context.cancellation && context.cancellation->IsSignaled()) {
                return ToolResult::Failure("The operation was cancelled.");
            }
            query(object, client, serial);
            if (!client.VerifyTarget(problem)) {
                return ToolResult::Failure(problem);
            }
        }
        if (context.cancellation && context.cancellation->IsSignaled()) {
            return ToolResult::Failure("The operation was cancelled.");
        }
        return ToolResult::SuccessWithData(object);
    }
};

}  // namespace

OwnedPointer<Tool> CreateDeviceListTool() {
    return OwnedPointer<Tool>(new DeviceListTool());
}

OwnedPointer<Tool> CreateDeviceConnectTool() {
    return OwnedPointer<Tool>(new DeviceConnectTool());
}

OwnedPointer<Tool> CreateDeviceInfoTool() {
    return OwnedPointer<Tool>(new DeviceInfoTool());
}

}  // namespace HarmonyMcp
