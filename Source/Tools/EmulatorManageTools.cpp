#include "Tools/EmulatorManageTools.h"

#include "Adapters/EmulatorClient.h"
#include "App/Configuration.h"
#include "Core/Path.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

#define DEVICE_TYPE_ENUM "\"enum\":[\"phone\",\"foldable\",\"widefold\",\"triplefold\",\"tablet\",\"2in1\",\"2in1 foldable\",\"wearable\",\"wearablekid\",\"TV\",\"car\"]"

const char* const listSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"images\":{\"type\":\"boolean\",\"description\":\"Also list the system images. Needs a network connection. Default false.\"},"
    "\"deviceType\":{\"type\":\"string\"," DEVICE_TYPE_ENUM ",\"description\":\"Only images for this type.\"}"
    "},\"additionalProperties\":false}";

const char* const createSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"name\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":64,\"description\":\"Letters A to Z, digits, spaces and underscores.\"},"
    "\"deviceType\":{\"type\":\"string\"," DEVICE_TYPE_ENUM ",\"description\":\"Type of the device. A computer is 2in1.\"},"
    "\"osVersion\":{\"type\":\"string\",\"description\":\"Exactly as shown by emulator_list with images=true. Default: the first downloaded image for the type.\"},"
    "\"screenProfile\":{\"type\":\"string\",\"maxLength\":64,\"description\":\"Name of a device model, for example MateBook Pro.\"},"
    "\"storageGigabytes\":{\"type\":\"integer\",\"minimum\":2,\"maximum\":1023,\"description\":\"Default 6.\"},"
    "\"memoryGigabytes\":{\"type\":\"integer\",\"minimum\":2,\"maximum\":32,\"description\":\"Default 4.\"}"
    "},\"required\":[\"name\",\"deviceType\"],\"additionalProperties\":false}";

const char* const deleteSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"name\":{\"type\":\"string\",\"minLength\":1},"
    "\"confirm\":{\"type\":\"boolean\",\"description\":\"Must be true. Ask the user first.\"}"
    "},\"required\":[\"name\"],\"additionalProperties\":false}";

const char* const imageInstallSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"deviceType\":{\"type\":\"string\"," DEVICE_TYPE_ENUM ",\"description\":\"Type of the device. A computer is 2in1.\"},"
    "\"osVersion\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Exactly as shown by emulator_list with images=true.\"},"
    "\"confirm\":{\"type\":\"boolean\",\"description\":\"Must be true. Ask the user first.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Wait up to this many seconds for the end. Default 20.\"}"
    "},\"required\":[\"deviceType\",\"osVersion\"],\"additionalProperties\":false}";

#undef DEVICE_TYPE_ENUM

const char* const noDownloadProblem =
    "The emulator program ended without a download and gave no reason. Huawei offers the download only in some regions. "
    "The agreement of the SDK must be accepted by the user; DevEco Studio shows both under Tools > Device Manager.";

bool CheckDirectory(const Configuration& configuration, const String& directory, const char* entryName, String& problem) {
    if (configuration.allowSystemDrive) {
        return true;
    }
    if (directory.IsEmpty()) {
        problem = String(entryName) + " is not set, and the default directory of the emulator program is on the system drive. "
            "Set it in the configuration file or in DevEco Studio.";
        return false;
    }
    if (IsOnSystemDrive(directory)) {
        problem = String(entryName) + " is on the system drive, which is not allowed: " + directory;
        return false;
    }
    return true;
}

bool FindDownloadedImage(const EmulatorClient& client, const String& deviceType, const String& osVersion, String& foundVersion, String& problem) {
    foundVersion.Clear();
    Array<EmulatorImage> images;
    if (!client.ListImages(deviceType, images, problem)) {
        return false;
    }
    for (size_t i = 0; i < images.Count(); ++i) {
        const EmulatorImage& image = images[i];
        if (!image.downloaded || !image.deviceType.EqualsIgnoreCase(deviceType)) {
            continue;
        }
        if (!osVersion.IsEmpty() && image.osVersion != osVersion) {
            continue;
        }
        foundVersion = image.osVersion;
        return true;
    }
    return true;
}

class ImageInstallTask : public JobTask {
public:
    ImageInstallTask(const Configuration& configuration, const String& deviceTypeText, const String& osVersionText)
        : usedConfiguration(configuration), deviceType(deviceTypeText), osVersion(osVersionText) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        EmulatorClient client(usedConfiguration, &cancellation);
        progress.Report(String("Downloading the system image"));
        Array<String> arguments;
        arguments.Push(String("-install"));
        arguments.Push(String("-deviceType"));
        arguments.Push(deviceType);
        arguments.Push(String("-osVersion"));
        arguments.Push(osVersion);
        if (!usedConfiguration.emulatorImageRoot.IsEmpty()) {
            arguments.Push(String("-imageRoot"));
            arguments.Push(usedConfiguration.emulatorImageRoot);
        }
        arguments.Push(String("-force"));
        const EmulatorOutcome outcome = client.Run(arguments, 4 * 60 * 60 * 1000);
        result = JsonValue::NewObject();
        result.SetText(String("deviceType"), deviceType);
        result.SetText(String("osVersion"), osVersion);
        if (!outcome.succeeded) {
            result.SetText(String("problem"), outcome.problem);
            return false;
        }
        String foundVersion;
        String problem;
        if (!FindDownloadedImage(client, deviceType, osVersion, foundVersion, problem)) {
            result.SetText(String("problem"), problem);
            return false;
        }
        if (foundVersion.IsEmpty()) {
            result.SetText(String("problem"), noDownloadProblem);
            return false;
        }
        result.SetBoolean(String("downloaded"), true);
        return true;
    }
private:
    const Configuration& usedConfiguration;
    String deviceType;
    String osVersion;
};

class EmulatorListTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "emulator_list",
            "List emulators",
            "Lists the emulators on this computer and, with images=true, the system images that can be used to create one.",
            listSchemaText);
        description.readOnly = true;
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        EmulatorClient client(*context.configuration, context.cancellation);
        Array<EmulatorInstance> instances;
        String problem;
        if (!client.ListInstances(instances, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue emulatorList = JsonValue::NewArray();
        for (size_t i = 0; i < instances.Count(); ++i) {
            const EmulatorInstance& instance = instances[i];
            JsonValue item = JsonValue::NewObject();
            item.SetText(String("name"), instance.name);
            if (!instance.deviceType.IsEmpty()) {
                item.SetText(String("deviceType"), instance.deviceType);
            }
            if (!instance.deviceModel.IsEmpty()) {
                item.SetText(String("deviceModel"), instance.deviceModel);
            }
            if (!instance.osVersion.IsEmpty()) {
                item.SetText(String("osVersion"), instance.osVersion);
            }
            if (!instance.instancePath.IsEmpty()) {
                item.SetText(String("path"), instance.instancePath);
            }
            if (instance.runningKnown) {
                item.SetBoolean(String("running"), instance.running);
            }
            emulatorList.Push(Move(item));
        }
        JsonValue data = JsonValue::NewObject();
        data.Set(String("emulators"), Move(emulatorList));
        if (arguments.GetBoolean(String("images"))) {
            Array<EmulatorImage> images;
            if (!client.ListImages(arguments.GetText(String("deviceType")), images, problem)) {
                return ToolResult::Failure(problem);
            }
            JsonValue imageList = JsonValue::NewArray();
            for (size_t i = 0; i < images.Count(); ++i) {
                const EmulatorImage& image = images[i];
                JsonValue item = JsonValue::NewObject();
                item.SetText(String("deviceType"), image.deviceType);
                item.SetText(String("osVersion"), image.osVersion);
                item.SetText(String("softwareVersion"), image.softwareVersion);
                item.SetText(String("releaseType"), image.releaseType);
                item.SetBoolean(String("downloaded"), image.downloaded);
                item.SetBoolean(String("upgradable"), image.upgradable);
                imageList.Push(Move(item));
            }
            data.Set(String("images"), Move(imageList));
        }
        return ToolResult::SuccessWithData(data);
    }
};

class EmulatorCreateTool : public Tool {
public:
    ToolDescription Describe() const override {
        return MakeToolDescription(
            "emulator_create",
            "Create an emulator",
            "Creates an emulator from a downloaded system image.",
            createSchemaText);
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const Configuration& configuration = *context.configuration;
        String problem;
        if (!CheckDirectory(configuration, configuration.emulatorInstancePath, "emulatorInstancePath", problem)) {
            return ToolResult::Failure(problem);
        }
        const String name = arguments.GetText(String("name"));
        const String deviceType = arguments.GetText(String("deviceType"));
        const String osVersion = arguments.GetText(String("osVersion"));
        const String screenProfile = arguments.GetText(String("screenProfile"));
        if (screenProfile.StartsWith(String("-"))) {
            return ToolResult::Failure(String("screenProfile is not valid."));
        }

        EmulatorClient client(configuration, context.cancellation);
        String foundVersion;
        if (!FindDownloadedImage(client, deviceType, osVersion, foundVersion, problem)) {
            return ToolResult::Failure(problem);
        }
        if (foundVersion.IsEmpty()) {
            return ToolResult::Failure(
                String("No downloaded system image fits the type ") + deviceType +
                (osVersion.IsEmpty() ? String() : String(" and the version ") + osVersion) +
                ". See emulator_list with images=true. Images are downloaded in DevEco Studio under Tools > "
                "Device Manager or with emulator_image_install.");
        }

        EmulatorCreateRequest request;
        request.name = name;
        request.deviceType = deviceType;
        request.osVersion = foundVersion;
        request.screenProfile = screenProfile;
        request.storageGigabytes = arguments.GetInteger(String("storageGigabytes"), 0);
        request.memoryGigabytes = arguments.GetInteger(String("memoryGigabytes"), 0);
        if (!client.Create(request, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("name"), name);
        data.SetText(String("deviceType"), deviceType);
        data.SetText(String("osVersion"), foundVersion);
        data.SetBoolean(String("created"), true);
        return ToolResult::SuccessWithData(data);
    }
};

class EmulatorDeleteTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "emulator_delete",
            "Delete an emulator",
            "Deletes an emulator and all of its data. The system image stays.",
            deleteSchemaText);
        description.destructive = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String name = arguments.GetText(String("name"));
        if (!arguments.GetBoolean(String("confirm"))) {
            return ToolResult::Failure(
                String("This deletes the emulator ") + name +
                " with all of its data. Ask the user, then call emulator_delete again with confirm=true.");
        }
        EmulatorClient client(*context.configuration, context.cancellation);
        String problem;
        if (!client.Delete(name, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("name"), name);
        data.SetBoolean(String("deleted"), true);
        return ToolResult::SuccessWithData(data);
    }
};

class EmulatorImageInstallTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "emulator_image_install",
            "Download a system image",
            "Downloads a system image of several gigabytes for emulators. Huawei offers this only in some regions. "
            "Returns a jobId.",
            imageInstallSchemaText);
        description.openWorld = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String deviceType = arguments.GetText(String("deviceType"));
        const String osVersion = arguments.GetText(String("osVersion"));
        if (!arguments.GetBoolean(String("confirm"))) {
            return ToolResult::Failure(
                String("This downloads several gigabytes for ") + deviceType + ", " + osVersion +
                ". Ask the user, then call emulator_image_install again with confirm=true.");
        }
        if (osVersion.StartsWith(String("-"))) {
            return ToolResult::Failure(String("osVersion is not valid."));
        }
        const Configuration& configuration = *context.configuration;
        String problem;
        if (!CheckDirectory(configuration, configuration.emulatorImageRoot, "emulatorImageRoot", problem)) {
            return ToolResult::Failure(problem);
        }
        const String title = String("Download ") + deviceType + " " + osVersion;
        return StartJob(context, title, OwnedPointer<JobTask>(new ImageInstallTask(configuration, deviceType, osVersion)),
            arguments.GetInteger(String("waitSeconds"), 20));
    }
};

}  // namespace

OwnedPointer<Tool> CreateEmulatorListTool() {
    return OwnedPointer<Tool>(new EmulatorListTool());
}

OwnedPointer<Tool> CreateEmulatorCreateTool() {
    return OwnedPointer<Tool>(new EmulatorCreateTool());
}

OwnedPointer<Tool> CreateEmulatorDeleteTool() {
    return OwnedPointer<Tool>(new EmulatorDeleteTool());
}

OwnedPointer<Tool> CreateEmulatorImageInstallTool() {
    return OwnedPointer<Tool>(new EmulatorImageInstallTool());
}

}  // namespace HarmonyMcp
