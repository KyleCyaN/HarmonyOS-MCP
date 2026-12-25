#include "App/Configuration.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr size_t maximumConfigurationBytes = 1024 * 1024;
constexpr DWORD registryKeyNameUnits = 256;

bool IsAllowedEntry(const String& name) {
    if (name == "devecoHome" || name == "emulatorImageRoot" || name == "emulatorInstancePath" || name == "cacheRoot") {
        return true;
    }
    if (name == "projectRoots" || name == "allowSystemDrive" || name == "allowDeviceShell") {
        return true;
    }
    return false;
}

// Reads a REG_SZ value: size first, then content.
bool ReadRegistryText(HKEY key, const wchar_t* subKeyName, const wchar_t* valueName, String& text) {
    text.Clear();
    DWORD byteCount = 0;
    LSTATUS status = RegGetValueW(key, subKeyName, valueName, RRF_RT_REG_SZ, nullptr, nullptr, &byteCount);
    if (status != ERROR_SUCCESS || byteCount == 0) {
        return false;
    }
    Array<wchar_t> buffer;
    buffer.Reserve(byteCount / sizeof(wchar_t) + 1);
    for (size_t i = 0; i < byteCount / sizeof(wchar_t) + 1; ++i) {
        buffer.Push(L'\0');
    }
    DWORD contentBytes = byteCount;
    status = RegGetValueW(key, subKeyName, valueName, RRF_RT_REG_SZ, nullptr, buffer.Data(), &contentBytes);
    if (status != ERROR_SUCCESS) {
        return false;
    }
    size_t unitCount = static_cast<size_t>(contentBytes) / sizeof(wchar_t);
    while (unitCount > 0 && buffer[unitCount - 1] == L'\0') {
        --unitCount;
    }
    text = WideToUtf8(buffer.Data(), unitCount);
    return true;
}

String FindRegisteredDevecoHome(HKEY root, REGSAM viewFlag) {
    HKEY uninstallKey = nullptr;
    if (RegOpenKeyExW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_READ | viewFlag, &uninstallKey) != ERROR_SUCCESS) {
        return String();
    }
    String result;
    DWORD subKeyIndex = 0;
    for (;;) {
        wchar_t subKeyName[registryKeyNameUnits];
        DWORD subKeyNameUnits = registryKeyNameUnits;
        const LSTATUS enumerateStatus = RegEnumKeyExW(
            uninstallKey, subKeyIndex, subKeyName, &subKeyNameUnits, nullptr, nullptr, nullptr, nullptr);
        ++subKeyIndex;
        if (enumerateStatus == ERROR_MORE_DATA) {
            continue;   // the name is longer than any valid key name
        }
        if (enumerateStatus != ERROR_SUCCESS) {
            break;
        }
        String displayName;
        if (!ReadRegistryText(uninstallKey, subKeyName, L"DisplayName", displayName)) {
            continue;
        }
        if (!displayName.StartsWith(String("DevEco Studio"))) {
            continue;
        }
        String installLocation;
        if (!ReadRegistryText(uninstallKey, subKeyName, L"InstallLocation", installLocation) || installLocation.IsEmpty()) {
            continue;
        }
        const String hdcPath = JoinPath(installLocation, String("sdk\\default\\openharmony\\toolchains\\hdc.exe"));
        if (FileExists(hdcPath)) {
            result = NormalizePath(installLocation);
            break;
        }
    }
    RegCloseKey(uninstallKey);
    return result;
}

// Returns false with problem set when the entry exists with the wrong kind.
bool ReadTextEntry(const JsonValue& object, const char* name, String& value, String& problem) {
    const JsonValue* entry = object.Find(String(name));
    if (entry == nullptr) {
        return true;
    }
    if (!entry->IsText()) {
        problem = String::Format("Configuration entry %s has the wrong type", name);
        return false;
    }
    if (!entry->AsText().IsEmpty()) {
        value = entry->AsText();
    }
    return true;
}

bool ReadBooleanEntry(const JsonValue& object, const char* name, bool& value, String& problem) {
    const JsonValue* entry = object.Find(String(name));
    if (entry == nullptr) {
        return true;
    }
    if (entry->Kind() != JsonKind::Boolean) {
        problem = String::Format("Configuration entry %s has the wrong type", name);
        return false;
    }
    value = entry->AsBoolean();
    return true;
}

// An empty value is accepted and gives an empty normalized path.
bool CheckAbsolutePath(const String& value, String& normalized) {
    normalized.Clear();
    if (value.IsEmpty()) {
        return true;
    }
    if (!IsAbsolutePath(value)) {
        return false;
    }
    normalized = NormalizePath(value);
    return !normalized.IsEmpty();
}

constexpr size_t maximumSettingsBytes = 4 * 1024 * 1024;

// Reads one entry of a properties file; the last matching line wins.
String ReadPropertiesEntry(const String& path, const char* name) {
    String content;
    uint32_t systemError = 0;
    if (!ReadWholeFile(path, maximumSettingsBytes, content, systemError)) {
        return String();
    }
    String result;
    const Array<String> lines = content.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (line.IsEmpty() || line.StartsWith(String("#")) || line.StartsWith(String("!"))) {
            continue;
        }
        const size_t separator = line.IndexOf(String("="));
        if (separator == String::notFound) {
            continue;
        }
        if (line.Substring(0, separator).Trim() != String(name)) {
            continue;
        }
        result = line.Substring(separator + 1).Trim().Replace(String("\\\\"), String("\\"));
    }
    return result;
}

String FindDevecoSettingsDirectory(const Configuration& configuration, const ConfigurationEnvironment& environment) {
    const String propertiesPath = environment.Variable(String("DEVECOSTUDIO_PROPERTIES"));
    if (!propertiesPath.IsEmpty()) {
        const String entry = ReadPropertiesEntry(propertiesPath, "idea.config.path");
        if (IsAbsolutePath(entry)) {
            return NormalizePath(entry);
        }
    }
    const String applicationData = environment.Variable(String("APPDATA"));
    if (applicationData.IsEmpty() || configuration.devecoHome.IsEmpty()) {
        return String();
    }
    String productInfo;
    uint32_t systemError = 0;
    if (!ReadWholeFile(JoinPath(configuration.devecoHome, String("product-info.json")), maximumSettingsBytes, productInfo, systemError)) {
        return String();
    }
    JsonValue root;
    JsonParseError parseError;
    if (!ParseJson(productInfo, root, parseError)) {
        return String();
    }
    const String directoryName = root.GetText(String("dataDirectoryName"));
    if (directoryName.IsEmpty() || directoryName.Contains(String("\\")) || directoryName.Contains(String("/")) ||
        directoryName.Contains(String(".."))) {
        return String();
    }
    return NormalizePath(JoinPath(JoinPath(applicationData, String("Huawei")), directoryName));
}

String DecodeXmlText(const String& text) {
    return text.Replace(String("&lt;"), String("<"))
        .Replace(String("&gt;"), String(">"))
        .Replace(String("&quot;"), String("\""))
        .Replace(String("&apos;"), String("'"))
        .Replace(String("&amp;"), String("&"));
}

String ReadOptionValue(const String& xml, const char* optionName) {
    String marker("name=\"");
    marker.Append(optionName);
    marker.Append("\"");
    const size_t nameIndex = xml.IndexOf(marker);
    if (nameIndex == String::notFound) {
        return String();
    }
    const size_t elementStart = nameIndex + marker.Length();
    const size_t elementEnd = xml.IndexOf(String(">"), elementStart);
    if (elementEnd == String::notFound) {
        return String();
    }
    const size_t valueIndex = xml.IndexOf(String("value=\""), elementStart);
    if (valueIndex == String::notFound || valueIndex >= elementEnd) {
        return String();
    }
    const size_t valueStart = valueIndex + 7;
    const size_t valueEnd = xml.IndexOf(String("\""), valueStart);
    if (valueEnd == String::notFound || valueEnd > elementEnd) {
        return String();
    }
    return DecodeXmlText(xml.Substring(valueStart, valueEnd - valueStart));
}

void UseDevecoDirectory(const String& value, bool allowSystemDrive, String& target) {
    if (!target.IsEmpty() || !IsAbsolutePath(value)) {
        return;
    }
    const String normalized = NormalizePath(value);
    if (normalized.IsEmpty() || (!allowSystemDrive && IsOnSystemDrive(normalized))) {
        return;
    }
    target = normalized;
}

}  // namespace

String SystemEnvironment::Variable(const String& name) const {
    const WideString wideName(name);
    DWORD bufferUnits = 32768;
    for (;;) {
        Array<wchar_t> buffer;
        buffer.Reserve(static_cast<size_t>(bufferUnits));
        for (size_t i = 0; i < static_cast<size_t>(bufferUnits); ++i) {
            buffer.Push(L'\0');
        }
        const DWORD written = GetEnvironmentVariableW(wideName.Data(), buffer.Data(), bufferUnits);
        if (written == 0) {
            return String();
        }
        if (written < bufferUnits) {
            return WideToUtf8(buffer.Data(), static_cast<size_t>(written));
        }
        bufferUnits = written + 1;
    }
}

String SystemEnvironment::RegisteredDevecoHome() const {
    String result = FindRegisteredDevecoHome(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY);
    if (!result.IsEmpty()) {
        return result;
    }
    result = FindRegisteredDevecoHome(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY);
    if (!result.IsEmpty()) {
        return result;
    }
    return FindRegisteredDevecoHome(HKEY_CURRENT_USER, KEY_WOW64_64KEY);
}

String SystemEnvironment::CurrentDirectory() const {
    DWORD units = 260;
    for (;;) {
        Array<wchar_t> buffer;
        buffer.Reserve(static_cast<size_t>(units));
        for (size_t i = 0; i < static_cast<size_t>(units); ++i) {
            buffer.Push(L'\0');
        }
        const DWORD written = GetCurrentDirectoryW(units, buffer.Data());
        if (written == 0) {
            return String();
        }
        if (written < units) {
            return WideToUtf8(buffer.Data(), static_cast<size_t>(written));
        }
        units = written + 1;
    }
}

String Configuration::SdkPath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("sdk"));
}

String Configuration::HdcPath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("sdk\\default\\openharmony\\toolchains\\hdc.exe"));
}

String Configuration::EmulatorPath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("tools\\emulator\\Emulator.exe"));
}

String Configuration::NodePath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("tools\\node\\node.exe"));
}

String Configuration::HvigorScriptPath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("tools\\hvigor\\bin\\hvigorw.js"));
}

String Configuration::OhpmScriptPath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("tools\\ohpm\\bin\\pm-cli.js"));
}

String Configuration::CodeLinterScriptPath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("plugins\\codelinter\\run\\index.js"));
}

String Configuration::JavaHomePath() const {
    if (devecoHome.IsEmpty()) {
        return String();
    }
    return JoinPath(devecoHome, String("jbr"));
}

bool Configuration::CheckReadPath(const String& path, String& resolvedPath, String& problem) const {
    resolvedPath.Clear();
    problem.Clear();
    if (!IsAbsolutePath(path) || NormalizePath(path).IsEmpty()) {
        problem = String::Format("The path must be an absolute Windows path: %s", path.Data());
        return false;
    }
    resolvedPath = ResolveRealPath(path);
    if (resolvedPath.IsEmpty()) {
        problem = String::Format("The path cannot be resolved: %s", path.Data());
        return false;
    }
    bool allowed = false;
    for (size_t i = 0; i < projectRoots.Count(); ++i) {
        const String root = ResolveRealPath(projectRoots[i]);
        if (!root.IsEmpty() && IsPathInside(resolvedPath, root)) {
            allowed = true;
            break;
        }
    }
    if (!allowed && !cacheRoot.IsEmpty()) {
        const String root = ResolveRealPath(cacheRoot);
        if (!root.IsEmpty() && IsPathInside(resolvedPath, root)) {
            allowed = true;
        }
    }
    if (!allowed) {
        resolvedPath.Clear();
        problem = String::Format("The path is outside of the allowed project directories: %s", path.Data());
        return false;
    }
    return true;
}

bool Configuration::CheckWritePath(const String& path, String& resolvedPath, String& problem) const {
    if (!CheckReadPath(path, resolvedPath, problem)) {
        return false;
    }
    if (!allowSystemDrive && IsOnSystemDrive(resolvedPath)) {
        resolvedPath.Clear();
        problem = String::Format("Writing to the system drive is not allowed: %s", path.Data());
        return false;
    }
    return true;
}

bool LoadConfiguration(const String& configurationFile, const ConfigurationEnvironment& environment, Configuration& configuration, String& problem) {
    configuration = Configuration();
    problem.Clear();

    if (!configurationFile.IsEmpty()) {
        String fileText;
        uint32_t systemError = 0;
        if (!ReadWholeFile(configurationFile, maximumConfigurationBytes, fileText, systemError)) {
            problem = String::Format(
                "Cannot read the configuration file %s: %s", configurationFile.Data(), DescribeSystemError(systemError).Data());
            return false;
        }
        JsonValue root;
        JsonParseError parseError;
        if (!ParseJson(fileText, root, parseError)) {
            problem = String::Format(
                "The configuration file is not valid JSON: %s at byte %zu", parseError.message.Data(), parseError.byteOffset);
            return false;
        }
        if (!root.IsObject()) {
            problem = String("The configuration file must contain a JSON object");
            return false;
        }
        for (size_t i = 0; i < root.Count(); ++i) {
            const JsonMember& member = root.MemberAt(i);
            if (!IsAllowedEntry(member.name)) {
                problem = String::Format("Unknown configuration entry: %s", member.name.Data());
                return false;
            }
        }
        if (!ReadTextEntry(root, "devecoHome", configuration.devecoHome, problem)) {
            return false;
        }
        if (!ReadTextEntry(root, "emulatorImageRoot", configuration.emulatorImageRoot, problem)) {
            return false;
        }
        if (!ReadTextEntry(root, "emulatorInstancePath", configuration.emulatorInstancePath, problem)) {
            return false;
        }
        if (!ReadTextEntry(root, "cacheRoot", configuration.cacheRoot, problem)) {
            return false;
        }
        if (!ReadBooleanEntry(root, "allowSystemDrive", configuration.allowSystemDrive, problem)) {
            return false;
        }
        if (!ReadBooleanEntry(root, "allowDeviceShell", configuration.allowDeviceShell, problem)) {
            return false;
        }
        const JsonValue* roots = root.Find(String("projectRoots"));
        if (roots != nullptr) {
            if (!roots->IsArray()) {
                problem = String("Configuration entry projectRoots has the wrong type");
                return false;
            }
            for (size_t i = 0; i < roots->Count(); ++i) {
                const JsonValue& item = roots->ItemAt(i);
                if (!item.IsText()) {
                    problem = String("Configuration entry projectRoots has the wrong type");
                    return false;
                }
                if (!item.AsText().IsEmpty()) {
                    configuration.projectRoots.Push(item.AsText());
                }
            }
        }
        if (!configuration.devecoHome.IsEmpty()) {
            configuration.devecoHomeSource = String("config");
        }
    }

    const String variableDevecoHome = environment.Variable(String("HARMONY_MCP_DEVECO_HOME"));
    if (configuration.devecoHome.IsEmpty() && !variableDevecoHome.IsEmpty()) {
        configuration.devecoHome = variableDevecoHome;
        configuration.devecoHomeSource = String("environment");
    }
    const String variableImageRoot = environment.Variable(String("HARMONY_MCP_IMAGE_ROOT"));
    if (configuration.emulatorImageRoot.IsEmpty() && !variableImageRoot.IsEmpty()) {
        configuration.emulatorImageRoot = variableImageRoot;
    }
    const String variableInstancePath = environment.Variable(String("HARMONY_MCP_INSTANCE_PATH"));
    if (configuration.emulatorInstancePath.IsEmpty() && !variableInstancePath.IsEmpty()) {
        configuration.emulatorInstancePath = variableInstancePath;
    }
    const String variableCacheRoot = environment.Variable(String("HARMONY_MCP_CACHE_ROOT"));
    if (configuration.cacheRoot.IsEmpty() && !variableCacheRoot.IsEmpty()) {
        configuration.cacheRoot = variableCacheRoot;
    }
    if (configuration.projectRoots.IsEmpty()) {
        const Array<String> parts = environment.Variable(String("HARMONY_MCP_PROJECT_ROOTS")).Split(';');
        for (size_t i = 0; i < parts.Count(); ++i) {
            if (!parts[i].IsEmpty()) {
                configuration.projectRoots.Push(parts[i]);
            }
        }
    }

    String normalized;
    if (!CheckAbsolutePath(configuration.devecoHome, normalized)) {
        problem = String::Format("Configuration entry devecoHome must be an absolute path: %s", configuration.devecoHome.Data());
        return false;
    }
    configuration.devecoHome = normalized;
    if (!CheckAbsolutePath(configuration.emulatorImageRoot, normalized)) {
        problem = String::Format("Configuration entry emulatorImageRoot must be an absolute path: %s", configuration.emulatorImageRoot.Data());
        return false;
    }
    configuration.emulatorImageRoot = normalized;
    if (!CheckAbsolutePath(configuration.emulatorInstancePath, normalized)) {
        problem = String::Format("Configuration entry emulatorInstancePath must be an absolute path: %s", configuration.emulatorInstancePath.Data());
        return false;
    }
    configuration.emulatorInstancePath = normalized;
    if (!CheckAbsolutePath(configuration.cacheRoot, normalized)) {
        problem = String::Format("Configuration entry cacheRoot must be an absolute path: %s", configuration.cacheRoot.Data());
        return false;
    }
    configuration.cacheRoot = normalized;
    for (size_t i = 0; i < configuration.projectRoots.Count(); ++i) {
        if (!CheckAbsolutePath(configuration.projectRoots[i], normalized)) {
            problem = String::Format("Configuration entry projectRoots must be an absolute path: %s", configuration.projectRoots[i].Data());
            return false;
        }
        configuration.projectRoots[i] = normalized;
    }

    if (configuration.devecoHome.IsEmpty()) {
        const String registeredHome = environment.RegisteredDevecoHome();
        if (!registeredHome.IsEmpty()) {
            if (!CheckAbsolutePath(registeredHome, normalized)) {
                problem = String::Format("Configuration entry devecoHome must be an absolute path: %s", registeredHome.Data());
                return false;
            }
            configuration.devecoHome = normalized;
            configuration.devecoHomeSource = String("registry");
        } else {
            configuration.devecoHomeSource.Clear();
        }
    }

    if (configuration.emulatorImageRoot.IsEmpty() || configuration.emulatorInstancePath.IsEmpty()) {
        const String settingsDirectory = FindDevecoSettingsDirectory(configuration, environment);
        if (!settingsDirectory.IsEmpty()) {
            String deviceManagerXml;
            uint32_t deviceManagerError = 0;
            if (ReadWholeFile(JoinPath(settingsDirectory, String("options\\deviceManager.xml")), maximumSettingsBytes, deviceManagerXml, deviceManagerError)) {
                UseDevecoDirectory(
                    ReadOptionValue(deviceManagerXml, "imageDeployPath"),
                    configuration.allowSystemDrive,
                    configuration.emulatorImageRoot);
                UseDevecoDirectory(
                    ReadOptionValue(deviceManagerXml, "openharmonyDeployPath"),
                    configuration.allowSystemDrive,
                    configuration.emulatorInstancePath);
            }
        }
    }

    if (configuration.projectRoots.IsEmpty()) {
        const String normalizedDirectory = NormalizePath(environment.CurrentDirectory());
        if (!normalizedDirectory.IsEmpty() && !ParentOf(normalizedDirectory).IsEmpty()) {
            bool insideSystemRoot = false;
            const String systemRootText = environment.Variable(String("SystemRoot"));
            const String normalizedSystemRoot = NormalizePath(systemRootText);
            if (!normalizedSystemRoot.IsEmpty() && IsPathInside(normalizedDirectory, normalizedSystemRoot)) {
                insideSystemRoot = true;
            }
            if (!insideSystemRoot) {
                configuration.projectRoots.Push(normalizedDirectory);
            }
        }
    }

    if (!configuration.allowSystemDrive) {
        if (!configuration.emulatorImageRoot.IsEmpty() && IsOnSystemDrive(configuration.emulatorImageRoot)) {
            problem = String::Format("Configuration entry emulatorImageRoot is on the system drive, which is not allowed: %s", configuration.emulatorImageRoot.Data());
            return false;
        }
        if (!configuration.emulatorInstancePath.IsEmpty() && IsOnSystemDrive(configuration.emulatorInstancePath)) {
            problem = String::Format("Configuration entry emulatorInstancePath is on the system drive, which is not allowed: %s", configuration.emulatorInstancePath.Data());
            return false;
        }
        if (!configuration.cacheRoot.IsEmpty() && IsOnSystemDrive(configuration.cacheRoot)) {
            problem = String::Format("Configuration entry cacheRoot is on the system drive, which is not allowed: %s", configuration.cacheRoot.Data());
            return false;
        }
    }
    return true;
}

}  // namespace HarmonyMcp
