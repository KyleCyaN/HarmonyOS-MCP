#include "Tools/LanguageScreenshotTool.h"

#include "Adapters/AppClient.h"
#include "Adapters/EmulatorClient.h"
#include "Adapters/HdcClient.h"
#include "Adapters/UiInspector.h"
#include "App/Application.h"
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
#include <windows.h>

namespace HarmonyMcp {

namespace {

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"emulator\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":100,\"description\":\"Name from emulator_list.\"},"
    "\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name.\"},"
    "\"languages\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":9,\"items\":{\"type\":\"string\","
    "\"enum\":[\"zh_CN\",\"zh_TW\",\"en_US\",\"ar\",\"ja\",\"es\",\"ru\",\"ko\",\"fr\"]}},"
    "\"saveTo\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Directory for the pictures inside a project root; it is created when missing.\"},"
    "\"overwrite\":{\"type\":\"boolean\",\"description\":\"Replace existing pictures. Default false.\"},"
    "\"longestSide\":{\"type\":\"integer\",\"minimum\":200,\"maximum\":4000,\"description\":\"Default 1200.\"},"
    "\"settleSeconds\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":20,\"description\":\"Minimum wait after launch before checking window stability. Default 8.\"},"
    "\"waitSeconds\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":50,\"description\":\"Default 50.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Default: the device of the emulator.\"}"
    "},\"required\":[\"emulator\",\"app\",\"languages\",\"saveTo\"],\"additionalProperties\":false}";

struct LanguageEntry {
    const char* name;
    const char* code;
};

const LanguageEntry languageEntries[] = {
    {"zh_CN", "zh_CN"},
    {"zh_TW", "zh_TW"},
    {"en_US", "en_US"},
    {"ar", "ar"},
    {"ja", "ja"},
    {"es", "4"},
    {"ru", "5"},
    {"ko", "7"},
    {"fr", "8"},
};

constexpr size_t languageCount = sizeof(languageEntries) / sizeof(languageEntries[0]);
constexpr int64_t languageWaitAttempts = 20;
constexpr int64_t languageWaitMilliseconds = 500;
constexpr int64_t languageReadAttempts = 5;
constexpr int64_t restartPauseMilliseconds = 1000;
constexpr int64_t defaultSettleSeconds = 8;
constexpr uint32_t parameterTimeoutMilliseconds = 10000;
constexpr size_t inlineBytesLimit = 16 * 1024 * 1024;
constexpr size_t inlinePictureLimit = 4;
constexpr uint32_t restoreBudgetMilliseconds = shutdownBudgetMilliseconds - 5000;

uint32_t Remaining(uint64_t deadline, uint32_t limit) {
    const uint64_t now = GetTickCount64();
    if (!deadline || now + limit <= deadline) {
        return limit;
    }
    return now >= deadline ? 0 : static_cast<uint32_t>(deadline - now);
}

// The task is the sole writer. Only the original caller reads the bytes, after
// observing job completion. Neither asynchronous job history nor paths own them.
class InlinePictures {
    struct State {
        volatile LONG owners = 1;
        Array<String> bytes;
        size_t total = 0;
    };
    State* state;
public:
    InlinePictures() : state(new State()) {}
    InlinePictures(const InlinePictures& other) : state(other.state) { InterlockedIncrement(&state->owners); }
    InlinePictures& operator=(const InlinePictures&) = delete;
    ~InlinePictures() {
        if (InterlockedDecrement(&state->owners) == 0) {
            delete state;
        }
    }
    void Save(String&& bytes) {
        if (bytes.Length() <= inlineBytesLimit - state->total) {
            state->total += bytes.Length();
            state->bytes.Push(Move(bytes));
        }
    }
    void Attach(ToolResult& answer, size_t expected) const {
        if (state->bytes.Count() == expected) {
            for (const String& bytes : state->bytes) {
                answer.AddImage(EncodeBase64(bytes), ImageMimeType(ImageFormat::Jpeg));
            }
        }
    }
};

const LanguageEntry* FindLanguage(const String& name) {
    for (size_t i = 0; i < languageCount; ++i) {
        if (name == String(languageEntries[i].name)) {
            return &languageEntries[i];
        }
    }
    return nullptr;
}

// Only round-trip locales represented by an emulator command. Do not map en-GB to en_US.
const LanguageEntry* RestorableLocale(const String& locale) {
    const String value = locale.Replace("_", "-");
    if (value == "en" || value == "en-US" || value == "en-Latn-US") {
        return FindLanguage("en_US");
    }
    if (value == "zh-Hans" || value == "zh-CN" || value == "zh-Hans-CN") {
        return FindLanguage("zh_CN");
    }
    if (value == "zh-Hant" || value == "zh-TW" || value == "zh-Hant-TW") {
        return FindLanguage("zh_TW");
    }
    const char* const locales[] = {"ar-Arab-EG", "ja-Jpan-JP", "es-Latn-ES", "ru-Cyrl-RU", "ko-Kore-KR", "fr-Latn-FR"};
    for (const char* localeName : locales) {
        const String full(localeName);
        const String language = full.Substring(0, 2);
        if (value == language || value == full || value == language + full.Substring(7)) {
            return FindLanguage(language);
        }
    }
    return nullptr;
}

const char* const localeParameter = "persist.global.locale";
const char* const languageParameter = "persist.global.language";

String ReadParameter(const HdcClient& client, const String& serial, const char* name, bool* missing = nullptr, uint64_t deadline = 0) {
    const uint32_t timeout = Remaining(deadline, parameterTimeoutMilliseconds);
    if (!timeout) {
        return String();
    }
    const HdcOutcome outcome = client.Shell(serial, String("param get ") + String(name), timeout);
    const String text = outcome.output.Trim();
    if (missing != nullptr) {
        *missing = outcome.succeeded && text.StartsWith("Get parameter \"persist.global.locale\" fail! errNum is:1002!");
    }
    return !outcome.succeeded || text.Contains(String("fail!")) ? String() : text;
}

// A fresh emulator can report an unrelated language. Retry the precise locale even when
// the fallback would succeed. Only persistently absent locales permit a regional fallback.
String OriginalLocale(const HdcClient& client, const String& serial, const Event& cancellation, bool& allowFallback) {
    allowFallback = false;
    bool alwaysMissing = true;
    for (int64_t attempt = 0; attempt < languageReadAttempts; ++attempt) {
        if (attempt > 0 && !PauseFor(&cancellation, static_cast<uint32_t>(languageWaitMilliseconds))) {
            return String();
        }
        bool missing = false;
        const String locale = ReadParameter(client, serial, localeParameter, &missing);
        if (!locale.IsEmpty()) {
            return locale;
        }
        alwaysMissing = alwaysMissing && missing;
    }
    if (!alwaysMissing || cancellation.IsSignaled()) {
        return String();
    }
    allowFallback = true;
    const String value = ReadParameter(client, serial, languageParameter);
    const Array<String> fields = value.Replace("_", "-").Split('-');
    return fields.Count() >= 2 && fields.Last().Length() == 2 ? value : String();
}

struct LanguageSettings {
    String emulatorName;
    PortOwnerFunction findOwner = nullptr;
    LocalDeviceIdentity identity;
    String serial;
    String bundleName;
    String directory;
    Array<String> languages;
    int64_t longestSide = 1200;
    int64_t settleSeconds = defaultSettleSeconds;
    bool overwrite = false;
};

class LanguageScreenshotTask : public JobTask {
public:
    LanguageScreenshotTask(const Configuration& toolConfiguration, const LanguageSettings& settings, const InlinePictures& pictures)
        : configuration(toolConfiguration), languageSettings(settings), inlinePictures(pictures) {
    }

    bool Run(const Event& cancellation, JobProgress& progress, JsonValue& result) override {
        result = JsonValue::NewObject();
        result.SetText(String("app"), languageSettings.bundleName);
        result.SetText(String("device"), languageSettings.serial);
        result.SetText(String("emulator"), languageSettings.emulatorName);
        SystemLock instance(EmulatorLockName(languageSettings.emulatorName));
        if (instance.Lock(0, &cancellation) != LockOutcome::Locked) {
            result.SetText("problem", "Cannot reserve the emulator. Check running jobs.");
            return false;
        }
        if (!OwnsDevice()) {
            result.SetText("problem", "The emulator or its device changed before the job started.");
            return false;
        }
        JsonValue pictures = JsonValue::NewArray();

        String problem;
        ProtectedOutputDirectory output;
        if (!output.Open(configuration, languageSettings.directory, problem)) {
            result.SetText("problem", problem);
            return false;
        }

        if (!languageSettings.overwrite) {
            for (const String& language : languageSettings.languages) {
                const String path = JoinPath(languageSettings.directory, languageSettings.bundleName + "-" + language + ".jpg");
                if (FileExists(path)) {
                    result.SetText("problem", String("Picture already exists. Choose another directory or set overwrite=true: ") + path);
                    return false;
                }
            }
        }
        const HdcClient client(configuration, &cancellation, &languageSettings.identity);
        const AppClient apps(client, languageSettings.serial, &languageSettings.identity);
        const UiInspector inspector(client, languageSettings.serial);
        AppDetails details;
        if (!apps.ReadDetails(languageSettings.bundleName, details, problem)) {
            result.SetText("problem", problem);
            return false;
        }
        if (!IsValidComponentName(details.mainAbility)) {
            result.SetText("problem", "The app has no valid main ability.");
            return false;
        }

        bool allowFallback = false;
        const String originalText = OriginalLocale(client, languageSettings.serial, cancellation, allowFallback);
        result.SetText("originalLanguage", originalText);
        const LanguageEntry* const originalLanguage = RestorableLocale(originalText);
        if (originalLanguage == nullptr) {
            result.SetText(String("problem"), String("The present language of the device could not be restored later, so nothing was changed. "
                "Set a language with emulator_simulate first."));
            return false;
        }
        bool switchStarted = false;
        bool cancelled = false;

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
            if (!OwnsDevice()) {
                problem = "The emulator or its device changed before switching languages.";
                break;
            }
            const EmulatorOutcome simulated = EmulatorClient(configuration, &cancellation).Simulate(languageSettings.emulatorName, simulation);
            // A command interrupted after it started may still have changed the locale.
            switchStarted = switchStarted || simulated.started;
            if (!simulated.succeeded) {
                problem = simulated.problem;
                break;
            }
            const bool changed = WaitForLanguage(client, *language, allowFallback, &cancellation);
            if (cancellation.Wait(0)) {
                cancelled = true;
                break;
            }
            if (!OwnsDevice()) {
                problem = "The emulator or its device changed before stopping the app.";
                break;
            }
            if (!changed) {
                problem = String("The device ") + languageSettings.serial + String(" did not change to the language ") + languageName + String(".");
                break;
            }

            String stopProblem;
            if (!apps.Stop(languageSettings.bundleName, stopProblem)) {
                Array<int64_t> running;
                if (!OwnsDevice() || !apps.FindProcesses(languageSettings.bundleName, running, problem) || !running.IsEmpty()) {
                    problem = languageName + ": Could not confirm the app stopped. " + stopProblem;
                    break;
                }
            }
            if (!PauseFor(&cancellation, static_cast<uint32_t>(restartPauseMilliseconds))) {
                cancelled = true;
                break;
            }
            LaunchRequest request;
            request.bundleName = languageSettings.bundleName;
            request.abilityName = details.mainAbility;
            CaptureChoice choice;
            choice.bundleName = languageSettings.bundleName;
            choice.image.longestSide = static_cast<uint32_t>(languageSettings.longestSide);
            choice.image.quality = 85;
            bool relaunched = false;
            if (!LaunchAndWait(apps, request, inspector, choice, client, *language, allowFallback, cancellation, relaunched, problem)) {
                cancelled = cancellation.IsSignaled();
                problem = languageName + ": " + problem;
                break;
            }
            ImageResult image;
            if (!OwnsDevice()) {
                problem = "The emulator or its device changed before capturing the picture.";
                break;
            }
            if (!WaitForLanguage(client, *language, allowFallback, &cancellation)) {
                problem = languageName + ": Could not confirm the language before capture.";
                break;
            }
            if (!inspector.Capture(choice, image, problem)) {
                problem = languageName + String(": ") + problem;
                break;
            }
            if (!OwnsDevice()) {
                problem = "The emulator or its device changed during capture. The picture was discarded.";
                break;
            }
            if (cancellation.IsSignaled()) {
                cancelled = true;
                break;
            }
            const String fileName = languageSettings.bundleName + String("-") + languageName + String(".jpg");
            const String filePath = JoinPath(languageSettings.directory, fileName);
            if (!output.Write(filePath, image.bytes, languageSettings.overwrite, problem)) {
                problem = languageName + String(": The picture could not be written: ") + problem;
                break;
            }
            if (languageSettings.languages.Count() <= inlinePictureLimit) {
                inlinePictures.Save(Move(image.bytes));
            }

            JsonValue item = JsonValue::NewObject();
            item.SetText(String("language"), languageName);
            if (relaunched) {
                item.SetBoolean("relaunched", true);
            }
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

        if (switchStarted) {
            const uint64_t deadline = GetTickCount64() + restoreBudgetMilliseconds;
            Array<String> restore;
            restore.Push(String("-osLanguage"));
            restore.Push(String(originalLanguage->code));
            EmulatorOutcome restored;
            if (OwnsDevice()) {
                const uint32_t remaining = Remaining(deadline, restoreBudgetMilliseconds);
                if (remaining) {
                    restored = EmulatorClient(configuration, nullptr).Simulate(languageSettings.emulatorName, restore, remaining);
                } else {
                    restored.problem = "Timed out before restoring the original locale.";
                }
            } else {
                restored.problem = "The emulator or its device changed. The original locale could not be safely restored.";
            }
            const HdcClient restoreClient(configuration, nullptr, &languageSettings.identity);
            const bool verified = restored.succeeded &&
                WaitForLanguage(restoreClient, *originalLanguage, allowFallback, nullptr, originalText, deadline) && OwnsDevice();
            result.SetBoolean("languageRestored", verified);
            if (!verified) {
                result.SetText("restoreProblem", restored.succeeded ? String("The original locale was not verified.") : restored.problem);
                if (problem.IsEmpty()) {
                    problem = String("Could not restore the original locale: ") + originalText;
                }
            }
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
    bool LaunchAndWait(const AppClient& apps, const LaunchRequest& request, const UiInspector& inspector,
                       const CaptureChoice& choice, const HdcClient& client, const LanguageEntry& language,
                       bool& allowFallback, const Event& cancellation, bool& relaunched, String& problem) const {
        for (;;) {
            if (cancellation.IsSignaled() || !OwnsDevice()) {
                problem = "The emulator or its device changed before launching the app.";
                return false;
            }
            LaunchReport report;
            if (!apps.Launch(request, report, problem) ||
                !PauseFor(&cancellation, static_cast<uint32_t>(languageSettings.settleSeconds * 1000))) {
                return false;
            }
            const uint64_t deadline = GetTickCount64() + 5000;
            WindowEntry previous;
            bool absent = false;
            for (;;) {
                if (cancellation.IsSignaled() || !OwnsDevice()) {
                    problem = "The emulator or its device changed while waiting for the app.";
                    return false;
                }
                WindowEntry window;
                bool missing = false;
                if (inspector.ReadCaptureWindow(choice, window, problem, deadline, &missing)) {
                    if (previous.windowId == window.windowId && previous.processId == window.processId &&
                        previous.displayId == window.displayId && previous.area.left == window.area.left &&
                        previous.area.top == window.area.top && previous.area.right == window.area.right &&
                        previous.area.bottom == window.area.bottom) {
                        return true;
                    }
                    previous = window;
                } else if (!missing) {
                    return false;
                } else {
                    previous = WindowEntry();
                    if (absent) {
                        Array<int64_t> running;
                        if (!apps.FindProcesses(request.bundleName, running, problem)) {
                            return false;
                        }
                        if (running.IsEmpty()) {
                            if (relaunched) {
                                problem = "The app exited again before its window became ready.";
                                return false;
                            }
                            if (!WaitForLanguage(client, language, allowFallback, &cancellation)) {
                                problem = "Cannot confirm the language before relaunch.";
                                return false;
                            }
                            relaunched = true;
                            break;
                        }
                    }
                }
                absent = missing;
                const uint32_t pause = Remaining(deadline, 250);
                if (!pause || !PauseFor(&cancellation, pause)) {
                    problem = "The app window did not become visible and stable in time.";
                    return false;
                }
            }
        }
    }

    bool WaitForLanguage(const HdcClient& client, const LanguageEntry& language, bool& allowFallback,
                         const Event* cancellation, const String& exact = String(), uint64_t deadline = 0) const {
        for (int64_t attempt = 0; attempt < languageWaitAttempts; ++attempt) {
            if (!Remaining(deadline, parameterTimeoutMilliseconds) || !OwnsDevice()) {
                return false;
            }
            // Setting a language can create a previously absent locale. Once observed,
            // a stale language value must never substitute for it, even during restore.
            bool missing = false;
            String observed = ReadParameter(client, languageSettings.serial, localeParameter, &missing, deadline);
            if (!observed.IsEmpty()) {
                allowFallback = false;
            } else if (missing && allowFallback) {
                observed = ReadParameter(client, languageSettings.serial, languageParameter, nullptr, deadline);
            }
            if (exact.IsEmpty() ? RestorableLocale(observed) == &language : observed == exact) {
                return !deadline || GetTickCount64() <= deadline;
            }
            const uint32_t pause = Remaining(deadline, static_cast<uint32_t>(languageWaitMilliseconds));
            if (!pause || !PauseFor(cancellation, pause)) {
                return false;
            }
        }
        return false;
    }

    bool OwnsDevice() const {
        int64_t currentPid = 0;
        String problem;
        return languageSettings.identity.Verify(problem) &&
               IsDeviceOfEmulator(languageSettings.findOwner, languageSettings.serial, languageSettings.emulatorName,
                                  configuration.EmulatorPath(), configuration.emulatorInstancePath, &currentPid) &&
               currentPid == languageSettings.identity.ProcessId();
    }

    const Configuration& configuration;
    LanguageSettings languageSettings;
    InlinePictures inlinePictures;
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
        description.idempotent = false;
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
        int64_t processId = 0;
        const Configuration& settingsSource = *context.configuration;
        if (requestedDevice.IsEmpty()) {
            Array<DeviceEntry> devices;
            if (!client.ListDevices(devices, problem)) {
                return ToolResult::Failure(problem);
            }
            for (size_t i = 0; i < devices.Count(); ++i) {
                if (devices[i].state == String("Connected") && IsDeviceOfEmulator(findPortOwner, devices[i].serial, emulatorName,
                    settingsSource.EmulatorPath(), settingsSource.emulatorInstancePath, &processId)) {
                    if (!requestedDevice.IsEmpty()) {
                        return ToolResult::Failure("More than one device matches the emulator. Check the running instances.");
                    }
                    requestedDevice = devices[i].serial;
                }
            }
            if (requestedDevice.IsEmpty()) {
                return ToolResult::Failure(String("No connected device belongs to the emulator ") + emulatorName
                    + String(". Start it with emulator_start."));
            }
        } else if (!IsDeviceOfEmulator(findPortOwner, requestedDevice, emulatorName,
                                       settingsSource.EmulatorPath(), settingsSource.emulatorInstancePath, &processId)) {
            return ToolResult::Failure(String("The device ") + requestedDevice + String(" does not belong to the emulator ")
                + emulatorName + String("."));
        }
        String serial;
        if (!client.SelectDevice(requestedDevice, serial, problem)) {
            return ToolResult::Failure(problem);
        }
        LanguageSettings settings;
        if (!settings.identity.Capture(serial, problem, findPortOwner) || settings.identity.ProcessId() != processId) {
            return ToolResult::Failure("The emulator changed while selecting its device.");
        }
        settings.emulatorName = emulatorName;
        settings.findOwner = findPortOwner;
        settings.serial = serial;
        settings.bundleName = app;
        settings.directory = directory;
        settings.languages = languages;
        settings.longestSide = arguments.GetInteger(String("longestSide"), 1200);
        settings.overwrite = arguments.GetBoolean("overwrite", false);
        settings.settleSeconds = arguments.GetInteger(String("settleSeconds"), defaultSettleSeconds);

        const int64_t waitSeconds = arguments.GetInteger(String("waitSeconds"), 50);
        InlinePictures inlinePictures;
        ToolResult answer = StartJob(
            context,
            String("Pictures of ") + app,
            OwnedPointer<JobTask>(new LanguageScreenshotTask(*context.configuration, settings, inlinePictures)),
            waitSeconds, String(), serial);

        const JsonValue json = answer.ToJson();
        const JsonValue* data = json.Find(String("structuredContent"));
        if (data != nullptr && data->GetText(String("state")) == String("succeeded")) {
            inlinePictures.Attach(answer, languages.Count());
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
