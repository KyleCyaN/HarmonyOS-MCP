#include "Tools/EmulatorManageTools.h"

#include "Adapters/EmulatorClient.h"
#include "App/Configuration.h"
#include "Core/Path.h"
#include "Core/FileSystem.h"
#include "Core/WideString.h"

#include <windows.h>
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
    "\"osVersion\":{\"type\":\"string\",\"minLength\":1,\"description\":\"osVersion or softwareVersion from emulator_list with images=true.\"},"
    "\"confirm\":{\"type\":\"boolean\",\"description\":\"Must be true. Ask the user first.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Wait up to this many seconds for the end. Default 20.\"}"
    "},\"required\":[\"deviceType\",\"osVersion\"],\"additionalProperties\":false}";

#undef DEVICE_TYPE_ENUM

const char* const noDownloadProblem =
    "The emulator program ended without a download. The image is not marked downloaded in the selected image root. "
    "Check regional availability and the SDK agreement in DevEco Studio under Tools > Device Manager.";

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

String ImageStore(const Configuration& configuration) {
    String root = configuration.emulatorImageRoot;
    if (root.IsEmpty()) {
        const String local = SystemEnvironment().Variable("LOCALAPPDATA");
        if (local.IsEmpty()) {
            return String();
        }
        root = JoinPath(local, "Huawei\\Sdk");
    }
    return ResolveRealPath(JoinPath(root, "system-image"));
}

// Keep an existing store (or the nearest existing parent for a first
// install) stable while the vendor command uses the configured path.
class ImageRootGuard {
public:
    ~ImageRootGuard() {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }

    bool Open(const Configuration& config, const String& lockedStore, String& problem) {
        store = lockedStore;
        String parent = store;
        while (!parent.IsEmpty() && !DirectoryExists(parent)) {
            const String next = ParentOf(parent);
            if (next == parent) {
                break;
            }
            parent = next;
        }
        const WideString path(ExtendedPath(parent));
        if (!parent.IsEmpty()) {
            handle = CreateFileW(path.Data(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        }
        BY_HANDLE_FILE_INFORMATION info = {};
        if (handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY ||
            !SamePath(parent, ResolveRealPath(parent))) {
            problem = "Could not verify the emulator image store.";
            return false;
        }
        return Verify(config, problem);
    }

    bool Verify(const Configuration& config, String& problem) const {
        if (store.IsEmpty() || !SamePath(store, ImageStore(config))) {
            problem = "The emulator image directory changed during the operation.";
            return false;
        }
        return true;
    }

private:
    HANDLE handle = INVALID_HANDLE_VALUE;
    String store;
};

// One lock per resolved store, independent of the caller's image version spelling.
OwnedPointer<SystemLock> ReserveImageStore(const Configuration& configuration, const Event* cancellation, String& problem, ImageRootGuard& root) {
    const String store = ImageStore(configuration);
    if (store.IsEmpty() || (!configuration.allowSystemDrive && IsOnSystemDrive(store))) {
        problem = "Cannot verify the emulator image directory or it is on the system drive.";
        return OwnedPointer<SystemLock>();
    }
    const String lower = store.ToLower();
    uint64_t key = 14695981039346656037ULL;
    for (size_t i = 0; i < lower.Length(); ++i) {
        key ^= static_cast<unsigned char>(lower[i]);
        key *= 1099511628211ULL;
    }
    OwnedPointer<SystemLock> lock(new SystemLock(String::Format("HarmonyMcp-ImageStore-%llu", static_cast<unsigned long long>(key))));
    if (lock->Lock(0, cancellation) != LockOutcome::Locked || !SamePath(store, ImageStore(configuration))) {
        problem = "Cannot reserve the emulator image directory. Check running jobs.";
        return OwnedPointer<SystemLock>();
    }
    if (!root.Open(configuration, store, problem)) {
        return OwnedPointer<SystemLock>();
    }
    return lock;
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
        if (!osVersion.IsEmpty() && image.osVersion != osVersion && image.softwareVersion != osVersion) {
            continue;
        }
        foundVersion = image.osVersion;
        return true;
    }
    return true;
}

// -force must never be replayed over an installed image or a partial file.
// The installer can leave one empty version/device directory pair on failure.
bool EmptyInstallTarget(const String& path, int levels = 2) {
    Array<DirectoryEntry> entries;
    uint32_t error = 0;
    if (!ListDirectory(path, entries, error)) {
        return levels == 2 && (error == ERROR_PATH_NOT_FOUND || error == ERROR_FILE_NOT_FOUND);
    }
    return entries.IsEmpty() || (levels > 0 && entries.Count() == 1 && entries[0].isDirectory && !entries[0].isLink &&
        EmptyInstallTarget(JoinPath(path, entries[0].name), levels - 1));
}

class ImageInstallTask : public JobTask {
public:
    ImageInstallTask(const Configuration& configuration, const String& deviceTypeText, const String& osVersionText)
        : usedConfiguration(configuration), deviceType(deviceTypeText), osVersion(osVersionText) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText("deviceType", deviceType);
        result.SetText("osVersion", osVersion);
        String problem;
        ImageRootGuard root;
        const auto imageLock = ReserveImageStore(usedConfiguration, &cancellation, problem, root);
        if (!imageLock) {
            result.SetText("problem", problem);
            return false;
        }
        EmulatorClient client(usedConfiguration, &cancellation);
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
        const String store = ImageStore(usedConfiguration);
        const bool fresh = !usedConfiguration.emulatorImageRoot.IsEmpty() && EmptyInstallTarget(store);
        const uint64_t deadline = GetTickCount64() + 4 * 60 * 60 * 1000;
        for (int attempt = 1; ; ++attempt) {
            if (!root.Verify(usedConfiguration, problem)) {
                result.SetText("problem", problem);
                return false;
            }
            if (attempt > 1 && !EmptyInstallTarget(store)) {
                result.SetText("problem", "Download interrupted. The image directory contains data. Automatic retry skipped.");
                result.SetText("reason", "downloadInterrupted");
                return false;
            }
            const uint64_t now = GetTickCount64();
            if (cancellation.IsSignaled() || now >= deadline) {
                result.SetText("problem", cancellation.IsSignaled() ? "The operation was cancelled." : "Image installation timed out.");
                return false;
            }
            progress.Report(String::Format("Downloading the system image (attempt %d)", attempt));
            result.SetInteger("attempts", attempt);
            const EmulatorOutcome outcome = client.Run(arguments, static_cast<uint32_t>(deadline - now));
            if (!outcome.completed) {
                result.SetText("problem", outcome.problem);
                return false;
            }
            // The installer may write errors to either stream and still exit with zero.
            const String diagnostic = (outcome.output + "\n" + outcome.problem).ToLower();
            if (diagnostic.Contains("available only in the chinese mainland")) {
                result.SetText("problem", "The emulator installer reports that downloads are available only in the Chinese mainland.");
                result.SetText("reason", "regionUnavailable");
                return false;
            }
            const bool certificate = diagnostic.Contains("certificate verify failed") || diagnostic.Contains("certificate has expired") ||
                diagnostic.Contains("self-signed certificate") || diagnostic.Contains("hostname mismatch");
            const bool tls = !certificate && (diagnostic.Contains("bad record mac") || diagnostic.Contains("unexpected eof while reading"));
            const bool transfer = !certificate && (tls || diagnostic.Contains("connection reset by peer"));
            if (transfer && attempt < 3 && fresh) {
                result.SetText("retryReason", tls ? "tlsTransferInterrupted" : "connectionReset");
                const uint32_t delay = attempt == 1 ? 2 : 5;
                progress.Report(String::Format("Transfer interrupted. Checking for a safe retry in %u seconds.", delay));
                if (!PauseFor(&cancellation, delay * 1000)) {
                    result.SetText("problem", "The operation was cancelled.");
                    return false;
                }
                continue;
            }
            if (transfer || diagnostic.Contains("download failed") || certificate) {
                result.SetText("reason", certificate ? "certificateVerificationFailed" : tls ? "tlsTransferInterrupted" : "downloadFailed");
                result.SetBoolean("retryable", transfer);
                result.SetText("problem", tls ?
                    "The image download was interrupted during TLS transfer. Check the connection before retrying." :
                    "The installer could not download the image. Check network access and certificate trust.");
                return false;
            }
            if (diagnostic.Contains("failed to open zip file") || diagnostic.Contains("can not unzip file")) {
                result.SetText("reason", "imageExtractionFailed");
                result.SetText("problem", "The installer could not open or extract the image archive. Check storage and permissions.");
                return false;
            }
            if (!outcome.succeeded) {
                result.SetText("problem", outcome.problem);
                return false;
            }
            break;
        }
        String foundVersion;
        if (!root.Verify(usedConfiguration, problem) || !FindDownloadedImage(client, deviceType, osVersion, foundVersion, problem) ||
            !root.Verify(usedConfiguration, problem)) {
            result.SetText(String("problem"), problem);
            return false;
        }
        if (foundVersion.IsEmpty()) {
            result.SetText(String("problem"), noDownloadProblem);
            return false;
        }
        result.SetText("osVersion", foundVersion);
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
        description.openWorld = true;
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
        ImageRootGuard root;
        const auto imageLock = ReserveImageStore(configuration, context.cancellation, problem, root);
        if (!imageLock) {
            return ToolResult::Failure(problem);
        }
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
        SystemLock instance(EmulatorLockName(name));
        if (instance.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the emulator. Check running jobs.");
        }
        if (!root.Verify(configuration, problem) || !client.Create(request, problem)) {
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
        SystemLock instance(EmulatorLockName(name));
        if (instance.Lock(0, context.cancellation) != LockOutcome::Locked) {
            return ToolResult::Failure("Cannot reserve the emulator. Check running jobs.");
        }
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
        description.destructive = true;
        description.idempotent = false;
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
