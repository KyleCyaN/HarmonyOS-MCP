#include "Tools/LanguageScreenshotTool.h"

#include "Adapters/AppClient.h"
#include "Adapters/EmulatorClient.h"
#include "Adapters/HdcClient.h"
#include "Adapters/UiInspector.h"
#include "App/Configuration.h"
#include "App/JobManager.h"
#include "Core/Base64.h"
#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/PortOwner.h"
#include "Core/Process.h"
#include "Core/String.h"
#include "Core/Thread.h"
#include "Tools/ToolSupport.h"

#include <stdint.h>

namespace HarmonyMcp {

namespace {

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"emulator\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":100,\"description\":\"Name from emulator_list.\"},"
    "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name.\"},"
    "\"languages\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":9,\"items\":{\"type\":\"string\","
    "\"enum\":[\"zh_CN\",\"zh_TW\",\"en_US\",\"ar\",\"ja\",\"es\",\"ru\",\"ko\",\"fr\"]}},"
    "\"saveTo\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Directory for the pictures inside a project root; it is created when missing.\"},"
    "\"longestSide\":{\"type\":\"integer\",\"minimum\":200,\"maximum\":4000,\"description\":\"Default 1200.\"},"
    "\"settleSeconds\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":20,\"description\":\"Wait after the start of the app. Default 3.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 50.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Default: the device of the emulator.\"}"
    "},\"required\":[\"emulator\",\"app\",\"languages\",\"saveTo\"],\"additionalProperties\":false}";

struct LanguageEntry {
    const char* name;
    const char* code;
    const char* systemPrefix;
};

const LanguageEntry languageEntries[] = {
    {"zh_CN", "zh_CN", "zh-Hans"},
    {"zh_TW", "zh_TW", "zh-Hant"},
    {"en_US", "en_US", "en"},
    {"ar", "ar", "ar"},
    {"ja", "ja", "ja"},
    {"es", "4", "es"},
    {"ru", "5", "ru"},
    {"ko", "7", "ko"},
    {"fr", "8", "fr"},
};

constexpr size_t languageCount = sizeof(languageEntries) / sizeof(languageEntries[0]);
constexpr int64_t languageWaitAttempts = 20;
constexpr int64_t languageWaitMilliseconds = 500;
constexpr int64_t languageReadAttempts = 5;
constexpr int64_t restartPauseMilliseconds = 1000;
constexpr uint32_t parameterTimeoutMilliseconds = 10000;
constexpr size_t pictureReadLimit = 16777216;
constexpr size_t inlinePictureLimit = 4;

const LanguageEntry* FindLanguage(const String& name) {
    for (size_t i = 0; i < languageCount; ++i) {
        if (name == String(languageEntries[i].name)) {
            return &languageEntries[i];
        }
    }
    return nullptr;
}

const LanguageEntry* FindLanguageByPrefix(const String& value) {
    for (size_t i = 0; i < languageCount; ++i) {
        if (value.StartsWith(String(languageEntries[i].systemPrefix))) {
            return &languageEntries[i];
        }
    }
    return nullptr;
}

String ReadParameter(const HdcClient& client, const String& serial, const char* name) {
    const HdcOutcome outcome = client.Shell(serial, String("param get ") + String(name), parameterTimeoutMilliseconds);
    const String text = outcome.output.Trim();
    return !outcome.succeeded || text.Contains(String("fail!")) ? String() : text;
}

// A new emulator has a wrong value in persist.global.language until a language is set, so the locale comes first.
String ReadLanguageParameter(const HdcClient& client, const String& serial) {
    const String locale = ReadParameter(client, serial, "persist.global.locale");
    return locale.IsEmpty() ? ReadParameter(client, serial, "persist.global.language") : locale;
}

// Waits until the device uses the language. False when it does not or when the work was cancelled.
bool WaitForLanguage(const HdcClient& client, const String& serial, const LanguageEntry& language, const Event* cancellation) {
    for (int64_t attempt = 0; attempt < languageWaitAttempts; ++attempt) {
        if (ReadLanguageParameter(client, serial).StartsWith(String(language.systemPrefix))) {
            return true;
        }
        if (!PauseFor(cancellation, static_cast<uint32_t>(languageWaitMilliseconds))) {
            return false;
        }
    }
    return false;
}

// True when the program that listens on the port of the device is the emulator with this name.
bool IsDeviceOfEmulator(PortOwnerFunction findOwner, const String& serial, const String& emulatorName) {
    const String prefix("127.0.0.1:");
    int64_t port = 0;
    if (!serial.StartsWith(prefix) || !serial.Substring(prefix.Length()).ParseInteger(port) || port < 1 || port > 65535) {
        return false;
    }
    const PortOwner owner = findOwner(static_cast<uint16_t>(port));
    for (size_t i = 1; i < owner.arguments.Count(); ++i) {
        const String& argument = owner.arguments[i];
        if (argument == emulatorName || argument.EndsWith(String("\\") + emulatorName) || argument.EndsWith(String("/") + emulatorName)) {
            return true;
        }
    }
    return false;
}

struct LanguageSettings {
    String emulatorName;
    String serial;
    String bundleName;
    String directory;
    Array<String> languages;
    int64_t longestSide = 1200;
    int64_t settleSeconds = 3;
};

class LanguageScreenshotTask : public JobTask {
public:
    LanguageScreenshotTask(const Configuration& toolConfiguration, const LanguageSettings& settings)
        : configuration(toolConfiguration), languageSettings(settings) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText(String("app"), languageSettings.bundleName);
        result.SetText(String("device"), languageSettings.serial);
        result.SetText(String("emulator"), languageSettings.emulatorName);
        JsonValue pictures = JsonValue::NewArray();

        uint32_t systemError = 0;
        if (!CreateDirectories(languageSettings.directory, systemError)) {
            result.SetText(String("problem"), String("The directory ") + languageSettings.directory
                + " could not be created: " + DescribeSystemError(systemError));
            return false;
        }

        const HdcClient client(configuration, &cancellation);
        const AppClient apps(client, languageSettings.serial);
        const UiInspector inspector(client, languageSettings.serial);

        String originalText;
        for (int64_t attempt = 0; attempt < languageReadAttempts && originalText.IsEmpty(); ++attempt) {
            if (attempt > 0 && !PauseFor(&cancellation, static_cast<uint32_t>(languageWaitMilliseconds))) {
                break;
            }
            originalText = ReadLanguageParameter(client, languageSettings.serial);
        }
        const LanguageEntry* const originalLanguage = FindLanguageByPrefix(originalText);
        if (originalLanguage == nullptr) {
            result.SetText(String("originalLanguage"), originalText);
            result.SetText(String("problem"), String("The present language of the device could not be restored later, so nothing was changed. "
                "Set a language with emulator_simulate first."));
            return false;
        }
        bool languageSet = false;
        bool cancelled = false;
        String problem;

        for (size_t i = 0; i < languageSettings.languages.Count(); ++i) {
            if (cancelled) {
                break;
            }
            const String& languageName = languageSettings.languages[i];
            const LanguageEntry* language = FindLanguage(languageName);
            if (language == nullptr) {
                problem = String("The language ") + languageName + String(" is not supported.");
                break;
            }
            progress.Report(String("Language ") + languageName);

            Array<String> simulation;
            simulation.Push(String("-osLanguage"));
            simulation.Push(String(language->code));
            languageSet = true;
            const EmulatorOutcome simulated = EmulatorClient(configuration, &cancellation).Simulate(languageSettings.emulatorName, simulation);
            if (!simulated.succeeded) {
                problem = simulated.problem;
                break;
            }
            const bool changed = WaitForLanguage(client, languageSettings.serial, *language, &cancellation);
            if (cancellation.Wait(0)) {
                cancelled = true;
                break;
            }
            if (!changed) {
                problem = String("The device ") + languageSettings.serial + String(" did not change to the language ") + languageName + String(".");
                break;
            }

            String ignoredProblem;
            (void)apps.Stop(languageSettings.bundleName, ignoredProblem);
            if (!PauseFor(&cancellation, static_cast<uint32_t>(restartPauseMilliseconds))) {
                cancelled = true;
                break;
            }
            LaunchRequest request;
            request.bundleName = languageSettings.bundleName;
            LaunchReport report;
            if (!apps.Launch(request, report, problem)) {
                problem = languageName + String(": ") + problem;
                break;
            }
            if (!PauseFor(&cancellation, static_cast<uint32_t>(languageSettings.settleSeconds * 1000))) {
                cancelled = true;
                break;
            }

            CaptureChoice choice;
            choice.bundleName = languageSettings.bundleName;
            choice.image.longestSide = static_cast<uint32_t>(languageSettings.longestSide);
            choice.image.quality = 85;
            ImageResult image;
            if (!inspector.Capture(choice, image, problem)) {
                problem = languageName + String(": ") + problem;
                break;
            }
            const String fileName = languageSettings.bundleName + String("-") + languageName + String(".jpg");
            const String filePath = JoinPath(languageSettings.directory, fileName);
            uint32_t writeError = 0;
            if (!WriteWholeFile(filePath, image.bytes, writeError)) {
                problem = languageName + String(": The picture could not be written: ") + DescribeSystemError(writeError);
                break;
            }

            JsonValue item = JsonValue::NewObject();
            item.SetText(String("language"), languageName);
            item.SetText(String("file"), filePath);
            item.SetInteger(String("width"), static_cast<int64_t>(image.width));
            item.SetInteger(String("height"), static_cast<int64_t>(image.height));

            Array<WindowEntry> windows;
            String windowProblem;
            if (inspector.ReadWindows(windows, windowProblem)) {
                int64_t referenceLayer = -1;
                bool hasReference = false;
                String coveredBy;
                for (size_t j = 0; j < windows.Count(); ++j) {
                    const WindowEntry& window = windows[j];
                    if (window.layer < 0) {
                        continue;
                    }
                    if (window.bundleName == languageSettings.bundleName) {
                        if (!hasReference || window.layer > referenceLayer) {
                            referenceLayer = window.layer;
                            hasReference = true;
                        }
                    } else if (window.focused) {
                        coveredBy = window.name + String(" of ") + window.bundleName;
                    }
                }
                if (hasReference && !coveredBy.IsEmpty()) {
                    item.SetText(String("coveredBy"), coveredBy);
                }
            }
            pictures.Push(Move(item));
        }

        if (languageSet) {
            Array<String> restore;
            restore.Push(String("-osLanguage"));
            restore.Push(String(originalLanguage->code));
            const EmulatorOutcome restored = EmulatorClient(configuration, nullptr).Simulate(languageSettings.emulatorName, restore);
            const HdcClient restoreClient(configuration, nullptr);
            result.SetBoolean(String("languageRestored"),
                restored.succeeded && WaitForLanguage(restoreClient, languageSettings.serial, *originalLanguage, nullptr));
        }

        result.Set(String("pictures"), Move(pictures));

        if (cancelled) {
            result.SetText(String("problem"), String("The operation was cancelled."));
            return false;
        }
        if (!problem.IsEmpty()) {
            result.SetText(String("problem"), problem);
            return false;
        }
        return true;
    }

private:
    const Configuration& configuration;
    LanguageSettings languageSettings;
};

class I18nScreenshotsTool : public Tool {
public:
    explicit I18nScreenshotsTool(PortOwnerFunction usedFunction) noexcept : findPortOwner(usedFunction) {
    }

    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "i18n_screenshots",
            "Pictures in several languages",
            "Switches an emulator to each language, starts the app, saves a picture of its window and restores the language at the end, which closes the app. "
            "The app must be installed. Work that needs longer than waitSeconds returns a jobId.",
            inputSchemaText);
        description.readOnly = false;
        description.destructive = true;
        description.idempotent = true;
        description.openWorld = false;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String emulatorName = arguments.GetText(String("emulator"));
        if (!IsValidEmulatorName(emulatorName)) {
            return ToolResult::Failure(String("The name of the emulator is not valid: ") + emulatorName);
        }
        const String app = arguments.GetText(String("app"));
        if (!IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        Array<String> languages;
        const JsonValue* languageList = arguments.Find(String("languages"));
        if (languageList != nullptr) {
            for (size_t i = 0; i < languageList->Count(); ++i) {
                const String name = languageList->ItemAt(i).AsText();
                for (size_t j = 0; j < languages.Count(); ++j) {
                    if (languages[j] == name) {
                        return ToolResult::Failure(String("The language ") + name + String(" is listed twice."));
                    }
                }
                languages.Push(name);
            }
        }
        String directory;
        String problem;
        if (!context.configuration->CheckWritePath(arguments.GetText(String("saveTo")), directory, problem)) {
            return ToolResult::Failure(problem);
        }
        const HdcClient client(*context.configuration, context.cancellation);
        String requestedDevice = arguments.GetText(String("device"));
        if (requestedDevice.IsEmpty()) {
            Array<DeviceEntry> devices;
            if (!client.ListDevices(devices, problem)) {
                return ToolResult::Failure(problem);
            }
            for (size_t i = 0; i < devices.Count(); ++i) {
                if (devices[i].state == String("Connected") && IsDeviceOfEmulator(findPortOwner, devices[i].serial, emulatorName)) {
                    requestedDevice = devices[i].serial;
                    break;
                }
            }
            if (requestedDevice.IsEmpty()) {
                return ToolResult::Failure(String("No connected device belongs to the emulator ") + emulatorName
                    + String(". Start it with emulator_start."));
            }
        } else if (!IsDeviceOfEmulator(findPortOwner, requestedDevice, emulatorName)) {
            return ToolResult::Failure(String("The device ") + requestedDevice + String(" does not belong to the emulator ")
                + emulatorName + String("."));
        }
        String serial;
        if (!client.SelectDevice(requestedDevice, serial, problem)) {
            return ToolResult::Failure(problem);
        }
        const AppClient apps(client, serial);
        AppDetails details;
        if (!apps.ReadDetails(app, details, problem)) {
            return ToolResult::Failure(problem);
        }

        LanguageSettings settings;
        settings.emulatorName = emulatorName;
        settings.serial = serial;
        settings.bundleName = app;
        settings.directory = directory;
        settings.languages = languages;
        settings.longestSide = arguments.GetInteger(String("longestSide"), 1200);
        settings.settleSeconds = arguments.GetInteger(String("settleSeconds"), 3);

        const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), 50);
        ToolResult answer = StartJob(
            context,
            String("Pictures of ") + app,
            OwnedPointer<JobTask>(new LanguageScreenshotTask(*context.configuration, settings)),
            waitSeconds);

        const JsonValue json = answer.ToJson();
        const JsonValue* data = json.Find(String("structuredContent"));
        if (data != nullptr && data->GetText(String("state")) == String("succeeded")) {
            const JsonValue* jobResult = data->Find(String("result"));
            if (jobResult != nullptr) {
                const JsonValue* pictures = jobResult->Find(String("pictures"));
                if (pictures != nullptr && pictures->Count() <= inlinePictureLimit) {
                    for (size_t i = 0; i < pictures->Count(); ++i) {
                        const String file = pictures->ItemAt(i).GetText(String("file"));
                        String bytes;
                        uint32_t systemError = 0;
                        if (!file.IsEmpty() && ReadWholeFile(file, pictureReadLimit, bytes, systemError)) {
                            answer.AddImage(EncodeBase64(bytes), String(ImageMimeType(ImageFormat::Jpeg)));
                        }
                    }
                }
            }
        }
        return answer;
    }

private:
    PortOwnerFunction findPortOwner;
};

}  // namespace

OwnedPointer<Tool> CreateI18nScreenshotsTool(PortOwnerFunction findPortOwner) {
    return OwnedPointer<Tool>(new I18nScreenshotsTool(findPortOwner != nullptr ? findPortOwner : FindPortOwner));
}

}  // namespace HarmonyMcp
