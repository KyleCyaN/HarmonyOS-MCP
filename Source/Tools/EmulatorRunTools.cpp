#include "Tools/EmulatorRunTools.h"

#include "Adapters/EmulatorClient.h"
#include "Adapters/HdcClient.h"
#include "App/Configuration.h"
#include "Tools/ToolSupport.h"

#include <winsock2.h>
#include <windows.h>

#pragma comment(lib, "ws2_32.lib")

namespace HarmonyMcp {

namespace {

constexpr ULONGLONG bootTimeoutMilliseconds = 300000;
constexpr uint32_t bootPollMilliseconds = 2000;

uint32_t TimeLeft(uint64_t deadline, uint32_t limit) {
    const uint64_t now = GetTickCount64();
    if (now >= deadline) {
        return 0;
    }
    return deadline - now > limit ? limit : static_cast<uint32_t>(deadline - now);
}

const char* const startSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"name\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Name of the emulator from emulator_list.\"},"
    "\"coldBoot\":{\"type\":\"boolean\",\"description\":\"Start without a saved state. Default false.\"},"
    "\"withoutWindow\":{\"type\":\"boolean\",\"description\":\"Start without a window. Default false.\"},"
    "\"hdcPort\":{\"type\":\"integer\",\"minimum\":10000,\"maximum\":16555,\"description\":\"Port for hdc. Default: a free port.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Wait up to this many seconds, then return a jobId. Default 40.\"}"
    "},\"required\":[\"name\"],\"additionalProperties\":false}";

const char* const stopSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"name\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Name of the emulator from emulator_list.\"}"
    "},\"required\":[\"name\"],\"additionalProperties\":false}";

const char* const simulateSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"name\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Name of the emulator from emulator_list.\"},"
    "\"action\":{\"type\":\"string\",\"enum\":[\"rotate_left\",\"rotate_right\",\"volume_up\",\"volume_down\",\"power\",\"shake\",\"fold\",\"battery\",\"charging\",\"location\",\"route\",\"light\",\"steps\",\"heart_rate\",\"system_language\",\"window_language\"]},"
    "\"foldState\":{\"type\":\"string\",\"enum\":[\"open\",\"close\",\"half-open\",\"vertical-open\",\"single\",\"double\",\"triple\",\"left-folded-right-half-folded\",\"left-half-folded-right-expanded\",\"left-expanded-right-folded\",\"left-half-folded-right-folded\",\"left-expanded-right-half-folded\",\"left-half-folded-right-half-folded\",\"left-folded-right-expanded\"],\"description\":\"For fold.\"},"
    "\"percent\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":100,\"description\":\"For battery.\"},"
    "\"enabled\":{\"type\":\"boolean\",\"description\":\"For charging.\"},"
    "\"city\":{\"type\":\"string\",\"enum\":[\"Beijing\",\"Shanghai\",\"New York\",\"London\",\"Paris\",\"Moscow\"],\"description\":\"For location. Has priority over coordinates.\"},"
    "\"latitude\":{\"type\":\"number\",\"minimum\":-90,\"maximum\":90,\"description\":\"For location.\"},"
    "\"longitude\":{\"type\":\"number\",\"minimum\":-180,\"maximum\":180,\"description\":\"For location.\"},"
    "\"altitude\":{\"type\":\"number\",\"minimum\":-10000,\"maximum\":10000,\"description\":\"For location.\"},"
    "\"bearing\":{\"type\":\"number\",\"minimum\":0,\"maximum\":359.99,\"description\":\"For location.\"},"
    "\"route\":{\"type\":\"string\",\"enum\":[\"running\",\"cycling\",\"driving\"],\"description\":\"For route.\"},"
    "\"lux\":{\"type\":\"number\",\"minimum\":0,\"maximum\":100000,\"description\":\"For light.\"},"
    "\"count\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":100000,\"description\":\"For steps.\"},"
    "\"beatsPerMinute\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":255,\"description\":\"For heart_rate.\"},"
    "\"language\":{\"type\":\"string\",\"enum\":[\"zh_CN\",\"en_US\",\"zh_TW\",\"ar\",\"es\",\"ru\",\"ja\",\"ko\",\"fr\"],\"description\":\"For system_language. window_language supports zh_CN and en_US.\"}"
    "},\"required\":[\"name\",\"action\"],\"additionalProperties\":false}";

bool IsPortFree(int64_t port) {
    WSADATA startupData;
    if (WSAStartup(MAKEWORD(2, 2), &startupData) != 0) {
        return false;
    }
    const SOCKET testSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (testSocket == INVALID_SOCKET) {
        WSACleanup();
        return false;
    }
    const BOOL exclusive = TRUE;
    (void)setsockopt(testSocket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                     reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<u_short>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool portIsFree = bind(testSocket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    closesocket(testSocket);
    WSACleanup();
    return portIsFree;
}

int64_t ChoosePort(const Array<DeviceEntry>& devices) {
    // Each call and each process starts at another port, so emulators that start at the same time get different ports.
    static volatile LONG startCount = 0;
    const int64_t offset = static_cast<int64_t>(GetCurrentProcessId() / 4) + InterlockedIncrement(&startCount) - 1;
    for (int i = 0; i < 500; ++i) {
        const int64_t port = 10000 + ((offset + i) % 3000) * 2;
        const String serial = String::Format("127.0.0.1:%d", static_cast<int>(port));
        bool used = false;
        for (size_t j = 0; j < devices.Count(); ++j) {
            if (devices[j].serial == serial) {
                used = true;
                break;
            }
        }
        if (!used && IsPortFree(port)) {
            return port;
        }
    }
    return 0;
}

class BootTask : public JobTask {
public:
    BootTask(const Configuration& usedConfiguration, const EmulatorStartRequest& options, const String& deviceSerial, PortOwnerFunction lookup)
        : configuration(usedConfiguration), request(options), serial(deviceSerial), findOwner(lookup) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText("name", request.name);
        result.SetText("device", serial);
        String problem;
        SystemLock instance(EmulatorLockName(request.name));
        if (instance.Lock(0, &cancellation) != LockOutcome::Locked) {
            result.SetText("problem", "Cannot reserve the emulator. Check running jobs.");
            return false;
        }
        progress.Report("Starting emulator");
        if (!IsPortFree(request.hdcPort)) {
            result.SetText("problem", "The requested hdc port is already in use.");
            return false;
        }
        if (!EmulatorClient(configuration, &cancellation).Start(request, problem)) {
            result.SetText("problem", problem);
            return false;
        }
        HdcClient client(configuration, &cancellation);
        progress.Report(String("Waiting for the device"));

        const uint64_t deadline = GetTickCount64() + bootTimeoutMilliseconds;
        LocalDeviceIdentity identity;
        for (;;) {
            if (IsDeviceReady(client, progress, result, identity, deadline)) {
                return true;
            }
            if (result.Find("problem") != nullptr) {
                return false;
            }
            const uint32_t pause = TimeLeft(deadline, bootPollMilliseconds);
            if (!pause) {
                result.SetText(String("problem"),
                               String("The emulator was started but its system was not ready after 300 seconds. "
                                      "Look at its window or start it with coldBoot=true."));
                return false;
            }
            if (!PauseFor(&cancellation, pause)) {
                result.SetText(String("problem"),
                               String("The operation was cancelled. The emulator may still be running; stop it with emulator_stop."));
                return false;
            }
        }
    }

private:
    bool IsDeviceReady(const HdcClient& client, JobProgress& progress, JsonValue& result,
                       LocalDeviceIdentity& identity, uint64_t deadline) const {
        Array<DeviceEntry> devices;
        String problem;
        // A failed listing counts as "device not found yet".
        const uint32_t listTimeout = TimeLeft(deadline, 15000);
        if (!listTimeout || !client.ListDevices(devices, problem, listTimeout)) {
            return false;
        }
        for (size_t i = 0; i < devices.Count(); ++i) {
            if (devices[i].serial != serial || devices[i].state != String("Connected")) {
                continue;
            }
            int64_t pid = 0;
            if (!IsDeviceOfEmulator(findOwner, serial, request.name, configuration.EmulatorPath(), configuration.emulatorInstancePath, &pid) ||
                (!identity.ProcessId() && !identity.Capture(serial, problem, findOwner)) ||
                identity.ProcessId() != pid || !identity.Verify(problem)) {
                result.SetText("problem", "Cannot verify that the connected device belongs to the requested emulator.");
                return false;
            }
            progress.Report(String("Waiting for the system"));
            const uint32_t timeout = TimeLeft(deadline, 10000);
            if (!timeout) {
                return false;
            }
            const HdcOutcome outcome = client.Shell(serial, String("param get bootevent.boot.completed"), timeout);
            if (!identity.Verify(problem)) {
                result.SetText("problem", problem);
                return false;
            }
            if (GetTickCount64() <= deadline && outcome.succeeded && outcome.output.Trim() == String("true")) {
                result.SetBoolean(String("ready"), true);
                return true;
            }
            return false;
        }
        return false;
    }

    const Configuration& configuration;
    EmulatorStartRequest request;
    String serial;
    PortOwnerFunction findOwner;
};

bool RequireParameter(const JsonValue& arguments, const String& action, const char* parameter, String& problem) {
    if (arguments.Find(String(parameter)) == nullptr) {
        problem = String("The action ") + action + String(" needs the parameter ") + String(parameter) + String(".");
        return false;
    }
    return true;
}

bool RequireText(const JsonValue& arguments, const String& action, const char* parameter, String& value, String& problem) {
    if (!RequireParameter(arguments, action, parameter, problem)) {
        return false;
    }
    value = arguments.GetText(String(parameter));
    return true;
}

bool RequireNumber(const JsonValue& arguments, const String& action, const char* parameter, double& value, String& problem) {
    if (!RequireParameter(arguments, action, parameter, problem)) {
        return false;
    }
    value = arguments.Find(String(parameter))->AsDouble();
    return true;
}

bool RequireInteger(const JsonValue& arguments, const String& action, const char* parameter, int64_t& value, String& problem) {
    if (!RequireParameter(arguments, action, parameter, problem)) {
        return false;
    }
    value = arguments.GetInteger(String(parameter));
    return true;
}

bool RequireBoolean(const JsonValue& arguments, const String& action, const char* parameter, bool& value, String& problem) {
    if (!RequireParameter(arguments, action, parameter, problem)) {
        return false;
    }
    value = arguments.GetBoolean(String(parameter));
    return true;
}

void AddOption(Array<String>& simulation, const char* option) {
    simulation.Push(String(option));
}

void AddOptionValue(Array<String>& simulation, const char* option, const String& value) {
    simulation.Push(String(option));
    simulation.Push(value);
}

bool BuildLocation(Array<String>& simulation, const JsonValue& arguments, const String& action, String& problem) {
    AddOption(simulation, "-gps");
    String city;
    if (RequireText(arguments, action, "city", city, problem) && !city.IsEmpty()) {
        AddOptionValue(simulation, "-city", city);
        return true;
    }
    // Without a city, latitude and longitude are both required.
    problem.Clear();
    double latitude = 0.0;
    double longitude = 0.0;
    if (!RequireNumber(arguments, action, "latitude", latitude, problem)) {
        return false;
    }
    if (!RequireNumber(arguments, action, "longitude", longitude, problem)) {
        return false;
    }
    AddOptionValue(simulation, "-latitude", String::Format("%.6f", latitude));
    AddOptionValue(simulation, "-longitude", String::Format("%.6f", longitude));
    if (const JsonValue* altitudeValue = arguments.Find(String("altitude"))) {
        AddOptionValue(simulation, "-altitude", String::Format("%.6f", altitudeValue->AsDouble()));
    }
    if (const JsonValue* bearingValue = arguments.Find(String("bearing"))) {
        AddOptionValue(simulation, "-bearing", String::Format("%.2f", bearingValue->AsDouble()));
    }
    return true;
}

bool BuildSensor(Array<String>& simulation, const JsonValue& arguments, const String& action, String& problem) {
    if (action == String("light")) {
        double lux = 0.0;
        if (!RequireNumber(arguments, action, "lux", lux, problem)) {
            return false;
        }
        AddOptionValue(simulation, "-sensor", String("-light"));
        simulation.Push(String::Format("%.1f", lux));
        return true;
    }
    if (action == String("steps")) {
        int64_t count = 0;
        if (!RequireInteger(arguments, action, "count", count, problem)) {
            return false;
        }
        AddOptionValue(simulation, "-sensor", String("-steps"));
        simulation.Push(String::FromInteger(count));
        return true;
    }
    int64_t beatsPerMinute = 0;
    if (!RequireInteger(arguments, action, "beatsPerMinute", beatsPerMinute, problem)) {
        return false;
    }
    AddOptionValue(simulation, "-sensor", String("-heartrate"));
    simulation.Push(String::FromInteger(beatsPerMinute));
    return true;
}

bool BuildSimulation(const JsonValue& arguments, Array<String>& simulation, String& problem) {
    simulation.Clear();
    const String action = arguments.GetText(String("action"));
    if (action == String("rotate_left")) {
        AddOptionValue(simulation, "-rotation", String("left"));
        return true;
    }
    if (action == String("rotate_right")) {
        AddOptionValue(simulation, "-rotation", String("right"));
        return true;
    }
    if (action == String("volume_up")) {
        AddOptionValue(simulation, "-volume", String("up"));
        return true;
    }
    if (action == String("volume_down")) {
        AddOptionValue(simulation, "-volume", String("down"));
        return true;
    }
    if (action == String("power")) {
        AddOption(simulation, "-power");
        return true;
    }
    if (action == String("shake")) {
        AddOption(simulation, "-shake");
        return true;
    }
    if (action == String("fold")) {
        String foldState;
        if (!RequireText(arguments, action, "foldState", foldState, problem)) {
            return false;
        }
        AddOptionValue(simulation, "-foldedState", foldState);
        return true;
    }
    if (action == String("battery")) {
        int64_t percent = 0;
        if (!RequireInteger(arguments, action, "percent", percent, problem)) {
            return false;
        }
        AddOptionValue(simulation, "-battery", String::FromInteger(percent));
        return true;
    }
    if (action == String("charging")) {
        bool enabled = false;
        if (!RequireBoolean(arguments, action, "enabled", enabled, problem)) {
            return false;
        }
        AddOptionValue(simulation, "-batteryStatus", enabled ? String("1") : String("0"));
        return true;
    }
    if (action == String("location")) {
        return BuildLocation(simulation, arguments, action, problem);
    }
    if (action == String("route")) {
        String route;
        if (!RequireText(arguments, action, "route", route, problem)) {
            return false;
        }
        if (route == String("running")) {
            AddOption(simulation, "-outdoorRunning");
            return true;
        }
        if (route == String("cycling")) {
            AddOption(simulation, "-outdoorCycling");
            return true;
        }
        if (route == String("driving")) {
            AddOption(simulation, "-drivingNavigation");
            return true;
        }
        problem = String("The route ") + route + String(" is not supported; use running, cycling or driving.");
        return false;
    }
    if (action == String("light") || action == String("steps") || action == String("heart_rate")) {
        return BuildSensor(simulation, arguments, action, problem);
    }
    if (action == String("system_language")) {
        String language;
        if (!RequireText(arguments, action, "language", language, problem)) {
            return false;
        }
        String languageCode = language;
        if (language == String("es")) {
            languageCode = "4";
        } else if (language == String("ru")) {
            languageCode = "5";
        } else if (language == String("ko")) {
            languageCode = "7";
        } else if (language == String("fr")) {
            languageCode = "8";
        }
        AddOptionValue(simulation, "-osLanguage", languageCode);
        return true;
    }
    if (action == String("window_language")) {
        String language;
        if (!RequireText(arguments, action, "language", language, problem)) {
            return false;
        }
        if (language == String("zh_CN")) {
            AddOptionValue(simulation, "-uiLanguage", String("0"));
            return true;
        }
        if (language == String("en_US")) {
            AddOptionValue(simulation, "-uiLanguage", String("1"));
            return true;
        }
        problem = String("The window of the emulator supports only zh_CN and en_US.");
        return false;
    }
    problem = String("Unknown action: ") + action + String(".");
    return false;
}

class EmulatorStartTool : public Tool {
    PortOwnerFunction findOwner;
public:
    explicit EmulatorStartTool(PortOwnerFunction lookup) : findOwner(lookup) {}
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "emulator_start", "Start an emulator",
            "Starts an emulator and waits until its system is ready, which takes one to two minutes. The result has "
            "the device serial for the other tools.",
            startSchemaText);
        description.readOnly = false;
        description.destructive = false;
        description.idempotent = false;
        description.openWorld = false;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String name = arguments.GetText(String("name"));
        EmulatorStartRequest request;
        request.name = name;
        request.coldBoot = arguments.GetBoolean(String("coldBoot"), false);
        request.withoutWindow = arguments.GetBoolean(String("withoutWindow"), false);
        request.hdcPort = arguments.GetInteger(String("hdcPort"), 0);
        String problem;
        if (request.hdcPort == 0) {
            const HdcClient deviceClient(*context.configuration, context.cancellation);
            Array<DeviceEntry> devices;
            if (!deviceClient.ListDevices(devices, problem)) {
                return ToolResult::Failure(problem);
            }
            request.hdcPort = ChoosePort(devices);
            if (request.hdcPort == 0) {
                return ToolResult::Failure(String("No free port was found for the emulator."));
            }
        }
        const String serial = String::Format("127.0.0.1:%d", static_cast<int>(request.hdcPort));
        return StartJob(context, String("Start emulator ") + name,
                        OwnedPointer<JobTask>(new BootTask(*context.configuration, request, serial, findOwner)),
                        arguments.GetInteger(String("waitSeconds"), 40), String(), serial);
    }
};

// A device can disappear from HDC while another job still holds its serial lock.
// In that case the running instance's details provide a candidate, never proof of ownership.
bool FindControlTarget(const ToolContext& context, const String& name, PortOwnerFunction findOwner,
                       EmulatorControlTarget& target, String& problem, uint64_t deadline) {
    const Configuration& configuration = *context.configuration;
    Array<DeviceEntry> devices;
    String hdcProblem;
    const uint32_t hdcTimeout = TimeLeft(deadline, 5000);
    if (hdcTimeout && HdcClient(configuration, context.cancellation).ListDevices(devices, hdcProblem, hdcTimeout)) {
        for (const DeviceEntry& device : devices) {
            if (IsDeviceOfEmulator(findOwner, device.serial, name, configuration.EmulatorPath(),
                                   configuration.emulatorInstancePath, &target.pid)) {
                if (!target.serial.IsEmpty()) {
                    problem = "Multiple devices match the emulator. Check the running instances.";
                    return false;
                }
                target.serial = device.serial;
            }
        }
        if (!target.serial.IsEmpty()) {
            return true;
        }
    }
    Array<EmulatorInstance> instances;
    if (!EmulatorClient(configuration, context.cancellation).ListInstances(instances, problem, TimeLeft(deadline, 30000))) {
        return false;
    }
    for (const EmulatorInstance& instance : instances) {
        if (instance.name != name) {
            continue;
        }
        if (!target.serial.IsEmpty() || !instance.runningKnown || !instance.running ||
            instance.hdcPort < 1 || instance.hdcPort > 65535) {
            problem = "Cannot verify a unique running emulator and its hdc port.";
            return false;
        }
        target.serial = String("127.0.0.1:") + String::FromInteger(instance.hdcPort);
    }
    if (target.serial.IsEmpty() || !IsDeviceOfEmulator(findOwner, target.serial, name, configuration.EmulatorPath(),
                                                       configuration.emulatorInstancePath, &target.pid)) {
        problem = "Cannot verify the emulator's hdc listener. Check the running instances.";
        if (!hdcProblem.IsEmpty()) {
            problem.Append(" ");
            problem.Append(hdcProblem);
        }
        return false;
    }
    return true;
}

// Reserve in the same order as BootTask and language screenshots: HDC serial, then instance.
bool ReserveEmulator(const ToolContext& context, const String& name, PortOwnerFunction findOwner,
                     Array<OwnedPointer<SystemLock>>& locks, EmulatorControlTarget& target, String& problem, uint64_t deadline) {
    target.findOwner = findOwner;
    if (!FindControlTarget(context, name, findOwner, target, problem, deadline) ||
        !target.identity.Capture(target.serial, problem, findOwner)) {
        return false;
    }
    if (target.identity.ProcessId() != target.pid) {
        problem = "The device changed while reserving the emulator. Try again.";
        return false;
    }
    locks.Push(OwnedPointer<SystemLock>(new SystemLock(DeviceLockName(target.serial))));
    if (locks.Last()->Lock(0, context.cancellation) != LockOutcome::Locked) {
        problem = "Cannot reserve the device. Check running jobs.";
        return false;
    }
    locks.Push(OwnedPointer<SystemLock>(new SystemLock(EmulatorLockName(name))));
    if (locks.Last()->Lock(0, context.cancellation) != LockOutcome::Locked) {
        problem = "Cannot reserve the emulator. Check running jobs.";
        return false;
    }
    EmulatorControlTarget current;
    if (!FindControlTarget(context, name, findOwner, current, problem, deadline)) {
        return false;
    }
    if (current.serial != target.serial || current.pid != target.pid || !target.identity.Verify(problem)) {
        problem = "The device changed while reserving the emulator. Try again.";
        return false;
    }
    return true;
}

class EmulatorStopTool : public Tool {
    PortOwnerFunction findOwner;
public:
    explicit EmulatorStopTool(PortOwnerFunction lookup) : findOwner(lookup) {}
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription("emulator_stop", "Stop an emulator",
                                                           "Shuts a running emulator down. Its data stays.",
                                                           stopSchemaText);
        description.readOnly = false;
        description.destructive = false;
        description.idempotent = false;
        description.openWorld = false;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String name = arguments.GetText(String("name"));
        const EmulatorClient client(*context.configuration, context.cancellation);
        String problem;
        Array<OwnedPointer<SystemLock>> locks;
        EmulatorControlTarget target;
        const uint64_t deadline = GetTickCount64() + 30000;
        if (!ReserveEmulator(context, name, findOwner, locks, target, problem, deadline)) {
            return ToolResult::Failure(problem);
        }
        if (!client.Stop(name, TimeLeft(deadline, 30000), problem, &target)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("name"), name);
        data.SetBoolean(String("stopped"), true);
        return ToolResult::SuccessWithData(data);
    }
};

class EmulatorSimulateTool : public Tool {
    PortOwnerFunction findOwner;
public:
    explicit EmulatorSimulateTool(PortOwnerFunction lookup) : findOwner(lookup) {}
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "emulator_simulate", "Simulate device events",
            "Simulates events on a running emulator: rotation, folding, buttons, battery, location, sensors and "
            "language. Computers (2in1) support only volume, light and language.",
            simulateSchemaText);
        description.readOnly = false;
        description.destructive = true;
        description.idempotent = false;
        description.openWorld = false;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String name = arguments.GetText(String("name"));
        const String action = arguments.GetText(String("action"));
        Array<String> simulation;
        String problem;
        if (!BuildSimulation(arguments, simulation, problem)) {
            return ToolResult::Failure(problem);
        }
        const EmulatorClient client(*context.configuration, context.cancellation);
        Array<OwnedPointer<SystemLock>> locks;
        EmulatorControlTarget target;
        if (!ReserveEmulator(context, name, findOwner, locks, target, problem, GetTickCount64() + 30000)) {
            return ToolResult::Failure(problem);
        }
        const EmulatorOutcome outcome = client.Simulate(name, simulation);
        if (!outcome.succeeded) {
            return ToolResult::Failure(outcome.problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("name"), name);
        data.SetText(String("action"), action);
        data.SetBoolean(String("done"), true);
        return ToolResult::SuccessWithData(data);
    }
};

}  // namespace

OwnedPointer<Tool> CreateEmulatorStartTool(PortOwnerFunction findOwner) {
    return OwnedPointer<Tool>(new EmulatorStartTool(findOwner != nullptr ? findOwner : FindPortOwner));
}

OwnedPointer<Tool> CreateEmulatorStopTool() {
    return CreateEmulatorStopTool(FindPortOwner);
}

OwnedPointer<Tool> CreateEmulatorStopTool(PortOwnerFunction findOwner) {
    return OwnedPointer<Tool>(new EmulatorStopTool(findOwner != nullptr ? findOwner : FindPortOwner));
}

OwnedPointer<Tool> CreateEmulatorSimulateTool() {
    return CreateEmulatorSimulateTool(FindPortOwner);
}

OwnedPointer<Tool> CreateEmulatorSimulateTool(PortOwnerFunction findOwner) {
    return OwnedPointer<Tool>(new EmulatorSimulateTool(findOwner != nullptr ? findOwner : FindPortOwner));
}

}  // namespace HarmonyMcp
