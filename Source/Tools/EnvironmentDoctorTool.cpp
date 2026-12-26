#include "Tools/EnvironmentDoctorTool.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr uint32_t hdcVersionTimeoutMilliseconds = 10000;

void AddMissingFile(DoctorFacts& facts, const char* label, const String& path) {
    if (!FileExists(path)) {
        facts.missingComponents.Push(String::Format("%s: %s", label, path.Data()));
    }
}

bool IsHypervisorPresent() {
    HMODULE library = LoadLibraryExW(L"WinHvPlatform.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) {
        return false;
    }
    using CapabilityFunction = HRESULT(WINAPI*)(int, void*, UINT32, UINT32*);
    FARPROC address = GetProcAddress(library, "WHvGetCapability");
    bool presentResult = false;
    if (address != nullptr) {
        CapabilityFunction capabilityFunction = reinterpret_cast<CapabilityFunction>(reinterpret_cast<void*>(address));
        BOOL present = FALSE;
        UINT32 writtenBytes = 0;
        const HRESULT capabilityResult = capabilityFunction(0, &present, sizeof(present), &writtenBytes);
        presentResult = capabilityResult == S_OK && present != FALSE;
    }
    FreeLibrary(library);
    return presentResult;
}

void ReadHdcVersion(const Configuration& configuration, const Event* cancellation, DoctorFacts& facts) {
    if (!FileExists(configuration.HdcPath())) {
        return;
    }
    ProcessRequest request;
    request.program = configuration.HdcPath();
    request.arguments.Push(String("-v"));
    request.timeoutMilliseconds = hdcVersionTimeoutMilliseconds;
    request.keepChildrenAlive = true;
    if (cancellation != nullptr) {
        request.cancelEvent = cancellation->Handle();
    }
    const ProcessResult result = RunProcess(request);
    if (result.status != ProcessStatus::Completed || result.exitCode != 0 || result.outputTruncated) {
        return;
    }
    const Array<String> lines = result.output.SplitLines();
    if (!lines.IsEmpty()) {
        facts.hdcVersion = lines[0].Trim();
    }
}

bool CompleteImage(const String& directory, const String& version, const String& architecture) {
    Array<DirectoryEntry> entries;
    uint32_t error = 0;
    if (!ListDirectory(directory, entries, error)) {
        return false;
    }
    const auto hasFile = [&entries](const char* name) {
        for (const DirectoryEntry& entry : entries) {
            if (entry.name.EqualsIgnoreCase(name) && !entry.isDirectory && !entry.isLink && entry.byteCount > 0) {
                return true;
            }
        }
        return false;
    };
    if (!hasFile("sdk-pkg.json") || !hasFile("system.img") || !hasFile("vendor.img") || !hasFile("userdata.img")) {
        return false;
    }
    if (architecture.EqualsIgnoreCase("pc_all_x86") &&
        (!hasFile("bzImage") || !hasFile("ramdisk.img") || !hasFile("sys_prod.img"))) {
        return false;
    }
    if (architecture.EqualsIgnoreCase("pc_all_x86")) {
        const String signatures = JoinPath(directory, "image_signature");
        Array<DirectoryEntry> files;
        if (!SamePath(ResolveRealPath(signatures), signatures) || !ListDirectory(signatures, files, error)) {
            return false;
        }
        const char* const payloads[] = {"bzImage", "ramdisk.img", "sys_prod.img", "system.img", "userdata.img", "vendor.img"};
        for (const char* payload : payloads) {
            bool found = false;
            for (const auto& file : files) {
                if (!file.isDirectory && !file.isLink && file.byteCount && file.name.EqualsIgnoreCase(String(payload) + ".hwp7s")) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                return false;
            }
        }
    }
    String text;
    JsonValue package;
    JsonParseError parse;
    if (!ReadWholeFile(JoinPath(directory, "sdk-pkg.json"), 1024 * 1024, text, error) || !ParseJson(text, package, parse)) {
        return false;
    }
    const JsonValue* data = package.Find("data");
    return data && !data->GetText("version").Trim().IsEmpty() &&
           data->GetText("path").EqualsIgnoreCase(String("system-image,") + version + "," + architecture);
}

void FindImages(DoctorFacts& facts) {
    const String base = JoinPath(facts.imageRoot, String("system-image"));
    Array<DirectoryEntry> versions;
    uint32_t systemError = 0;
    if (!ListDirectory(base, versions, systemError)) {
        if (systemError != ERROR_FILE_NOT_FOUND && systemError != ERROR_PATH_NOT_FOUND) {
            facts.incompleteImages.Push(String("Cannot enumerate ") + base);
        }
        return;
    }
    for (size_t i = 0; i < versions.Count(); ++i) {
        if (!versions[i].isDirectory || versions[i].isLink) {
            continue;
        }
        Array<DirectoryEntry> images;
        if (!ListDirectory(JoinPath(base, versions[i].name), images, systemError)) {
            facts.incompleteImages.Push(String("Cannot enumerate ") + versions[i].name);
            continue;
        }
        for (size_t j = 0; j < images.Count(); ++j) {
            if (images[j].isDirectory) {
                const String relative = versions[i].name + String("\\") + images[j].name;
                if (!images[j].isLink && CompleteImage(JoinPath(base, relative), versions[i].name, images[j].name)) {
                    facts.installedImages.Push(relative);
                } else {
                    facts.incompleteImages.Push(relative);
                }
            }
        }
    }
}

void ReadFreeSpace(DoctorFacts& facts) {
    String current = facts.imageRoot;
    while (!current.IsEmpty() && !DirectoryExists(current)) {
        current = ParentOf(current);
    }
    if (current.IsEmpty()) {
        return;
    }
    ULARGE_INTEGER availableBytes;
    availableBytes.QuadPart = 0;
    const WideString directoryText(ExtendedPath(current));
    if (GetDiskFreeSpaceExW(directoryText.Data(), &availableBytes, nullptr, nullptr) == FALSE) {
        return;
    }
    facts.freeBytes = static_cast<uint64_t>(availableBytes.QuadPart);
    facts.freeBytesKnown = true;
}

void AddSystemDriveFolder(DoctorFacts& facts, const String& base, const char* relative) {
    if (base.IsEmpty()) {
        return;
    }
    const String path = JoinPath(base, String(relative));
    if (DirectoryExists(path) && IsOnSystemDrive(path)) {
        facts.systemDriveFolders.Push(path);
    }
}

void AddCheck(JsonValue& checks, const char* name, const char* status, const String& message, const char* advice) {
    JsonValue check(JsonValue::NewObject());
    check.SetText("name", String(name));
    check.SetText("status", String(status));
    check.SetText("message", message);
    if (advice != nullptr) {
        check.SetText("advice", String(advice));
    }
    checks.Push(Move(check));
}

String JoinTexts(const Array<String>& texts) {
    String joined;
    for (size_t i = 0; i < texts.Count(); ++i) {
        if (i > 0) {
            joined.Append("; ");
        }
        joined.Append(texts[i]);
    }
    return joined;
}

class EnvironmentDoctorTool : public Tool {
public:
    ToolDescription Describe() const override;
    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override;
};

ToolDescription EnvironmentDoctorTool::Describe() const {
    ToolDescription description;
    description.name = "env_doctor";
    description.title = "Environment doctor";
    description.description =
        "Checks DevEco Studio, the SDK, hdc, virtualization, emulator images, disk space and the configuration of this "
        "server. Returns every check with its status and advice. Run this first when something does not work.";
    JsonValue schema;
    JsonParseError parseError;
    if (ParseJson(String("{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}"), schema, parseError)) {
        description.inputSchema = Move(schema);
    }
    description.readOnly = true;
    description.destructive = false;
    description.idempotent = true;
    description.openWorld = false;
    return description;
}

ToolResult EnvironmentDoctorTool::Execute(const JsonValue& arguments, const ToolContext& context) {
    (void)arguments;
    if (context.configuration == nullptr) {
        return ToolResult::Failure(String("The configuration is not available."));
    }
    SystemEnvironment environment;
    const DoctorFacts facts = CollectDoctorFacts(*context.configuration, environment, context.cancellation);
    return ToolResult::SuccessWithData(BuildDoctorReport(*context.configuration, facts));
}

}  // namespace

DoctorFacts CollectDoctorFacts(const Configuration& configuration, const ConfigurationEnvironment& environment, const Event* cancellation) {
    DoctorFacts facts;
    if (!configuration.devecoHome.IsEmpty()) {
        AddMissingFile(facts, "hdc", configuration.HdcPath());
        AddMissingFile(facts, "emulator", configuration.EmulatorPath());
        AddMissingFile(facts, "node", configuration.NodePath());
        AddMissingFile(facts, "hvigor", configuration.HvigorScriptPath());
        AddMissingFile(facts, "ohpm", configuration.OhpmScriptPath());
        AddMissingFile(facts, "codelinter", configuration.CodeLinterScriptPath());
        const String javaHome = configuration.JavaHomePath();
        if (!DirectoryExists(javaHome)) {
            facts.missingComponents.Push(String::Format("java: %s", javaHome.Data()));
        }
        const JsonValue sdk = configuration.ReadSdkMetadata();
        facts.sdkVersion = sdk.GetText("version");
        facts.sdkApiVersion = sdk.GetText("apiVersion");
        ReadHdcVersion(configuration, cancellation, facts);
    }

    facts.hypervisorPresent = IsHypervisorPresent();

    const String localData = environment.Variable(String("LOCALAPPDATA"));
    const String userProfile = environment.Variable(String("USERPROFILE"));
    facts.imageRoot = configuration.emulatorImageRoot;
    if (facts.imageRoot.IsEmpty() && !localData.IsEmpty()) {
        facts.imageRoot = JoinPath(localData, String("Huawei\\Sdk"));
    }

    if (!facts.imageRoot.IsEmpty()) {
        FindImages(facts);
        ReadFreeSpace(facts);
    }

    AddSystemDriveFolder(facts, localData, "Huawei\\Sdk");
    AddSystemDriveFolder(facts, localData, "Huawei\\Emulator\\deployed");
    AddSystemDriveFolder(facts, userProfile, ".hvigor");
    AddSystemDriveFolder(facts, userProfile, ".ohpm");
    return facts;
}

JsonValue BuildDoctorReport(const Configuration& configuration, const DoctorFacts& facts) {
    JsonValue checks(JsonValue::NewArray());

    if (configuration.devecoHome.IsEmpty()) {
        AddCheck(checks, "deveco_studio", "error", String("DevEco Studio was not found."),
                 "Install DevEco Studio or set devecoHome in the configuration file (or the variable HARMONY_MCP_DEVECO_HOME).");
    } else {
        AddCheck(checks, "deveco_studio", "ok",
                 String::Format("DevEco Studio: %s (source: %s)", configuration.devecoHome.Data(), configuration.devecoHomeSource.Data()),
                 nullptr);
    }

    if (!configuration.devecoHome.IsEmpty()) {
        if (facts.missingComponents.IsEmpty()) {
            AddCheck(checks, "components", "ok", String("All command line tools were found."), nullptr);
        } else {
            AddCheck(checks, "components", "error", String("Missing: ") + JoinTexts(facts.missingComponents),
                     "Repair or reinstall DevEco Studio.");
        }

        if (facts.sdkVersion.IsEmpty()) {
            AddCheck(checks, "sdk", "warning", String("The SDK version could not be read."),
                     "Open DevEco Studio once and check the SDK in its settings.");
        } else {
            AddCheck(checks, "sdk", "ok", String::Format("HarmonyOS SDK %s, API %s", facts.sdkVersion.Data(), facts.sdkApiVersion.Data()),
                     nullptr);
        }

        if (facts.hdcVersion.IsEmpty()) {
            AddCheck(checks, "hdc", "error", String("hdc does not run."), "Start hdc.exe -v in a terminal to see the reason.");
        } else {
            String hdcText = facts.hdcVersion;
            if (hdcText.StartsWith(String("Ver: "))) {
                hdcText = hdcText.Substring(5);
            }
            AddCheck(checks, "hdc", "ok", String("hdc ") + hdcText, nullptr);
        }
    }

    if (facts.hypervisorPresent) {
        AddCheck(checks, "virtualization", "ok", String("The Windows hypervisor is running."), nullptr);
    } else {
        AddCheck(checks, "virtualization", "warning", String("The Windows hypervisor is not running; the emulator cannot start."),
                 "Enable Hyper-V, Windows Hypervisor Platform and Virtual Machine Platform in the Windows features, enable "
                 "virtualization in the firmware, then restart. Real devices work without it.");
    }

    if (!facts.incompleteImages.IsEmpty()) {
        String message = String("Incomplete or unverified images: ") + JoinTexts(facts.incompleteImages);
        if (!facts.installedImages.IsEmpty()) {
            message.Append(String(". Installed images: ") + JoinTexts(facts.installedImages));
        }
        AddCheck(checks, "emulator_images", "warning", message,
                 "Check the image metadata and payload files in DevEco Studio under Tools > Device Manager.");
    } else if (facts.installedImages.IsEmpty()) {
        String imageMessage = facts.imageRoot.IsEmpty()
            ? String("No emulator image directory is known.")
            : String("No emulator image is installed in ") + facts.imageRoot + String(".");
        AddCheck(checks, "emulator_images", "warning", imageMessage,
                 "Download an image in DevEco Studio under Tools > Device Manager, or use a real device.");
    } else {
        AddCheck(checks, "emulator_images", "ok", String("Installed images: ") + JoinTexts(facts.installedImages), nullptr);
    }

    if (facts.freeBytesKnown) {
        const uint64_t gigabytes = facts.freeBytes / (1024 * 1024 * 1024);
        if (gigabytes < 20) {
            AddCheck(checks, "disk_space", "warning",
                     String::Format("Only %llu GB are free on the drive of %s.", static_cast<unsigned long long>(gigabytes), facts.imageRoot.Data()),
                     "An emulator image and its instance need about 20 GB.");
        } else {
            AddCheck(checks, "disk_space", "ok",
                     String::Format("%llu GB are free on the drive of %s.", static_cast<unsigned long long>(gigabytes), facts.imageRoot.Data()),
                     nullptr);
        }
    }

    if (!configuration.allowSystemDrive) {
        if (facts.systemDriveFolders.IsEmpty()) {
            AddCheck(checks, "system_drive", "ok", String("No HarmonyOS data was found on the system drive."), nullptr);
        } else {
            AddCheck(checks, "system_drive", "warning", String("HarmonyOS data is on the system drive: ") + JoinTexts(facts.systemDriveFolders),
                     "Move these folders to another drive in the DevEco Studio settings and set cacheRoot in the configuration file.");
        }
    }

    if (configuration.projectRoots.IsEmpty()) {
        AddCheck(checks, "project_roots", "warning", String("No project directory is configured, so no project can be opened."),
                 "Set projectRoots in the configuration file or the variable HARMONY_MCP_PROJECT_ROOTS.");
    } else {
        AddCheck(checks, "project_roots", "ok", String("Project directories: ") + JoinTexts(configuration.projectRoots), nullptr);
    }

    String overall = "ok";
    for (size_t i = 0; i < checks.Count(); ++i) {
        const JsonValue& check = checks.ItemAt(i);
        const String status = check.GetText("status");
        if (status == String("error")) {
            overall = "error";
            break;
        }
        if (status == String("warning")) {
            overall = "warning";
        }
    }

    JsonValue report(JsonValue::NewObject());
    report.SetText("status", overall);
    report.Set("checks", Move(checks));
    return report;
}

OwnedPointer<Tool> CreateEnvironmentDoctorTool() {
    return OwnedPointer<Tool>(new EnvironmentDoctorTool());
}

}  // namespace HarmonyMcp
