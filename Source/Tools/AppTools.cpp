#include "Tools/AppTools.h"

#include "Adapters/AppClient.h"
#include "Adapters/HdcClient.h"
#include "App/Configuration.h"
#include "Core/Path.h"
#include "Tools/ProjectBuildTool.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

class DeviceAppTool : public Tool {
public:
    explicit DeviceAppTool(PortOwnerFunction lookup) : findOwner(lookup) {}
protected:
    PortOwnerFunction findOwner;
};

class AppInstallTool : public DeviceAppTool {
public:
    using DeviceAppTool::DeviceAppTool;
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "app_install",
            "Install an app",
            "Installs the HAP and HSP files of one app on a device. An older version is replaced and keeps its data.",
            "{\"type\":\"object\",\"properties\":{"
            "\"packages\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":50,\"items\":{\"type\":\"string\",\"minLength\":1},"
            "\"description\":\"Absolute paths of .hap and .hsp files inside of an allowed project directory.\"},"
            "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"required\":[\"packages\"],\"additionalProperties\":false}");
        description.destructive = true;
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        // Path checks come before the device is chosen.
        Array<BuildArtifact> selected;
        const JsonValue* packages = arguments.Find(String("packages"));
        if (packages != nullptr) {
            for (size_t i = 0; i < packages->Count(); ++i) {
                String resolvedPath;
                String problem;
                if (!CheckInstallPath(*context.configuration, packages->ItemAt(i).AsText(), resolvedPath, problem)) {
                    return ToolResult::Failure(problem);
                }
                BuildArtifact file;
                file.path = resolvedPath;
                file.kind = ExtensionOf(resolvedPath).ToLower().Substring(1);
                if (!InspectArtifact(file, problem)) {
                    return ToolResult::Failure(problem);
                }
                selected.Push(Move(file));
            }
        }
        String serial;
        String problem;
        const HdcClient client(*context.configuration, context.cancellation);
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        LocalDeviceIdentity identity;
        if (!identity.Capture(serial, problem, findOwner)) {
            return ToolResult::Failure(problem);
        }
        SystemLock reservation(DeviceLockName(serial));
        if (reservation.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the device. Check running jobs.");
        }
        const AppClient apps(client, serial, &identity);
        InstallSnapshot snapshot;
        if (!snapshot.Prepare(*context.configuration, String(), selected, problem) ||
            !apps.Install(snapshot.Paths(), problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetBoolean(String("installed"), true);
        data.Set(String("packages"), TextArrayToJson(snapshot.Paths()));
        return ToolResult::SuccessWithData(data);
    }
};

class AppUninstallTool : public DeviceAppTool {
public:
    using DeviceAppTool::DeviceAppTool;
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "app_uninstall",
            "Uninstall an app",
            "Removes an app and its data from a device. Needs confirm=true.",
            "{\"type\":\"object\",\"properties\":{"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name, for example com.example.demo.\"},"
            "\"keepData\":{\"type\":\"boolean\",\"description\":\"Keep the data of the app. Default false.\"},"
            "\"confirm\":{\"type\":\"boolean\",\"description\":\"Must be true.\"},"
            "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"required\":[\"app\",\"confirm\"],\"additionalProperties\":false}");
        description.destructive = true;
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
        if (!arguments.GetBoolean(String("confirm"), false)) {
            return ToolResult::Failure(String("Uninstalling ") + app + " needs confirm=true.");
        }
        const bool keepData = arguments.GetBoolean(String("keepData"), false);
        String serial;
        String problem;
        const HdcClient client(*context.configuration, context.cancellation);
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        LocalDeviceIdentity identity;
        if (!identity.Capture(serial, problem, findOwner)) {
            return ToolResult::Failure(problem);
        }
        SystemLock reservation(DeviceLockName(serial));
        if (reservation.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the device. Check running jobs.");
        }
        const AppClient apps(client, serial, &identity);
        if (!apps.Uninstall(app, keepData, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("app"), app);
        data.SetBoolean(String("uninstalled"), true);
        return ToolResult::SuccessWithData(data);
    }
};

class AppLaunchTool : public DeviceAppTool {
public:
    using DeviceAppTool::DeviceAppTool;
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "app_launch",
            "Start an app",
            "Starts an app on a device. Opens the screen lock when it has no password.",
            "{\"type\":\"object\",\"properties\":{"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name, for example com.example.demo.\"},"
            "\"ability\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Default: the main ability.\"},"
            "\"module\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128},"
            "\"uri\":{\"type\":\"string\",\"maxLength\":2048},"
            "\"parameters\":{\"type\":\"object\",\"description\":\"Values for the want of the ability: texts, integers or booleans.\"},"
            "\"restart\":{\"type\":\"boolean\",\"description\":\"Stop the app first. Default false.\"},"
            "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"required\":[\"app\"],\"additionalProperties\":false}");
        description.destructive = true;  // restart can discard unsaved app state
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
        LaunchRequest request;
        request.bundleName = app;
        request.abilityName = arguments.GetText(String("ability"));
        request.moduleName = arguments.GetText(String("module"));
        request.uri = arguments.GetText(String("uri"));
        if (!request.abilityName.IsEmpty() && !IsValidComponentName(request.abilityName)) {
            return ToolResult::Failure(String("The name of the ability is not valid: ") + request.abilityName);
        }
        if (!request.moduleName.IsEmpty() && !IsValidComponentName(request.moduleName)) {
            return ToolResult::Failure(String("The name of the module is not valid: ") + request.moduleName);
        }
        const JsonValue* parameters = arguments.Find(String("parameters"));
        if (parameters != nullptr) {
            for (size_t i = 0; i < parameters->Count(); ++i) {
                const JsonMember& member = parameters->MemberAt(i);
                if (!IsValidComponentName(member.name)) {
                    return ToolResult::Failure(String("The name of the parameter is not valid: ") + member.name);
                }
                if (!member.value.IsText() && !member.value.IsInteger() && member.value.Kind() != JsonKind::Boolean) {
                    return ToolResult::Failure(String("The value of the parameter ") + member.name +
                        " is not valid. Only texts, integers and booleans are allowed.");
                }
                LaunchParameter parameter;
                parameter.name = member.name;
                parameter.value = member.value;
                request.parameters.Push(Move(parameter));
            }
        }
        request.restart = arguments.GetBoolean(String("restart"), false);
        String serial;
        String problem;
        const HdcClient client(*context.configuration, context.cancellation);
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        LocalDeviceIdentity identity;
        if (!identity.Capture(serial, problem, findOwner)) {
            return ToolResult::Failure(problem);
        }
        SystemLock reservation(DeviceLockName(serial));
        if (reservation.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the device. Check running jobs.");
        }
        const AppClient apps(client, serial, &identity);
        LaunchReport report;
        if (!apps.Launch(request, report, problem)) {
            return ToolResult::Failure(problem);
        }
        const Array<int64_t>& processIds = report.processIds;
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("app"), app);
        data.SetText(String("ability"), report.abilityName);
        const bool running = processIds.Count() > 0;
        data.SetBoolean(String("running"), running);
        JsonValue identifiers = JsonValue::NewArray();
        for (size_t i = 0; i < processIds.Count(); ++i) {
            identifiers.Push(JsonValue::FromInteger(processIds[i]));
        }
        data.Set(String("processIds"), Move(identifiers));
        if (report.wasLocked) {
            data.SetBoolean(String("unlocked"), true);
        }
        if (!running) {
            data.SetText(String("hint"), String("The app has no process. See crash_read with latest=true."));
        }
        return ToolResult::SuccessWithData(data);
    }
};

class AppStopTool : public DeviceAppTool {
public:
    using DeviceAppTool::DeviceAppTool;
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "app_stop",
            "Stop an app",
            "Ends all processes of an app.",
            "{\"type\":\"object\",\"properties\":{"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name, for example com.example.demo.\"},"
            "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"required\":[\"app\"],\"additionalProperties\":false}");
        description.destructive = true;
        description.idempotent = true;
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
        String serial;
        String problem;
        const HdcClient client(*context.configuration, context.cancellation);
        if (!client.SelectDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        LocalDeviceIdentity identity;
        if (!identity.Capture(serial, problem, findOwner)) {
            return ToolResult::Failure(problem);
        }
        SystemLock reservation(DeviceLockName(serial));
        if (reservation.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the device. Check running jobs.");
        }
        const AppClient apps(client, serial, &identity);
        if (!apps.Stop(app, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("app"), app);
        data.SetBoolean(String("stopped"), true);
        return ToolResult::SuccessWithData(data);
    }
};

class AppInfoTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "app_info",
            "Show apps",
            "Lists the installed apps of a device, or shows version, permissions, modules and abilities of one app.",
            "{\"type\":\"object\",\"properties\":{"
            "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name, for example com.example.demo.\"},"
            "\"filter\":{\"type\":\"string\",\"maxLength\":128,\"description\":\"Only for the list: part of the bundle name.\"},"
            "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
            "},\"additionalProperties\":false}");
        description.readOnly = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String app = arguments.GetText(String("app"));
        const String filter = arguments.GetText(String("filter"));
        if (!app.IsEmpty() && !IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        String serial;
        String problem;
        HdcClient client(*context.configuration, context.cancellation);
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        const AppClient apps(client, serial);
        if (app.IsEmpty()) {
            Array<String> bundleNames;
            if (!apps.ListApps(bundleNames, problem)) {
                return ToolResult::Failure(problem);
            }
            const String loweredFilter = filter.ToLower();
            JsonValue names = JsonValue::NewArray();
            for (size_t i = 0; i < bundleNames.Count(); ++i) {
                if (!loweredFilter.IsEmpty() && !bundleNames[i].ToLower().Contains(loweredFilter)) {
                    continue;
                }
                names.Push(JsonValue::FromText(bundleNames[i]));
            }
            JsonValue data = JsonValue::NewObject();
            data.SetText(String("device"), serial);
            data.SetInteger(String("count"), static_cast<int64_t>(names.Count()));
            data.Set(String("apps"), Move(names));
            return ToolResult::SuccessWithData(data);
        }
        AppDetails details;
        if (!apps.ReadDetails(app, details, problem)) {
            return ToolResult::Failure(problem);
        }
        Array<int64_t> processIds;
        if (!apps.FindProcesses(app, processIds, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("app"), app);
        data.SetText(String("versionName"), details.versionName);
        data.SetInteger(String("versionCode"), details.versionCode);
        data.SetText(String("vendor"), details.vendor);
        data.SetBoolean(String("debug"), details.isDebug);
        data.SetBoolean(String("systemApp"), details.isSystemApp);
        data.SetInteger(String("compatibleApiVersion"), details.compatibleApiVersion);
        data.SetInteger(String("targetApiVersion"), details.targetApiVersion);
        data.SetText(String("entryModule"), details.entryModule);
        data.SetText(String("mainAbility"), details.mainAbility);
        data.Set(String("modules"), TextArrayToJson(details.modules));
        JsonValue abilities = JsonValue::NewArray();
        for (size_t i = 0; i < details.abilities.Count(); ++i) {
            JsonValue ability = JsonValue::NewObject();
            ability.SetText(String("name"), details.abilities[i].name);
            ability.SetText(String("module"), details.abilities[i].module);
            ability.SetBoolean(String("visible"), details.abilities[i].visible);
            abilities.Push(Move(ability));
        }
        data.Set(String("abilities"), Move(abilities));
        data.Set(String("permissions"), TextArrayToJson(details.permissions));
        data.SetInteger(String("installTime"), details.installTime);
        data.SetInteger(String("updateTime"), details.updateTime);
        data.SetBoolean(String("running"), processIds.Count() > 0);
        JsonValue identifiers = JsonValue::NewArray();
        for (size_t i = 0; i < processIds.Count(); ++i) {
            identifiers.Push(JsonValue::FromInteger(processIds[i]));
        }
        data.Set(String("processIds"), Move(identifiers));
        return ToolResult::SuccessWithData(data);
    }
};

}  // namespace

OwnedPointer<Tool> CreateAppInstallTool() {
    return CreateAppInstallTool(FindPortOwner);
}

OwnedPointer<Tool> CreateAppInstallTool(PortOwnerFunction lookup) {
    return OwnedPointer<Tool>(new AppInstallTool(lookup));
}

OwnedPointer<Tool> CreateAppUninstallTool() {
    return CreateAppUninstallTool(FindPortOwner);
}

OwnedPointer<Tool> CreateAppUninstallTool(PortOwnerFunction lookup) {
    return OwnedPointer<Tool>(new AppUninstallTool(lookup));
}

OwnedPointer<Tool> CreateAppLaunchTool() {
    return CreateAppLaunchTool(FindPortOwner);
}

OwnedPointer<Tool> CreateAppLaunchTool(PortOwnerFunction lookup) {
    return OwnedPointer<Tool>(new AppLaunchTool(lookup));
}

OwnedPointer<Tool> CreateAppStopTool() {
    return CreateAppStopTool(FindPortOwner);
}

OwnedPointer<Tool> CreateAppStopTool(PortOwnerFunction lookup) {
    return OwnedPointer<Tool>(new AppStopTool(lookup));
}

OwnedPointer<Tool> CreateAppInfoTool() {
    return OwnedPointer<Tool>(new AppInfoTool());
}

}  // namespace HarmonyMcp
