#include "TestFramework.h"

#include "App/Configuration.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

class FakeEnvironment : public ConfigurationEnvironment {
public:
    Array<String> names;
    Array<String> values;
    String registeredHome;
    String directory;

    void SetVariable(const char* name, const char* value) {
        for (size_t i = 0; i < names.Count(); ++i) {
            if (names[i] == name) {
                values[i] = value;
                return;
            }
        }
        names.Push(String(name));
        values.Push(String(value));
    }

    String Variable(const String& name) const override {
        for (size_t i = 0; i < names.Count(); ++i) {
            if (names[i] == name) {
                return values[i];
            }
        }
        return String();
    }

    String RegisteredDevecoHome() const override {
        return registeredHome;
    }

    String CurrentDirectory() const override {
        return directory;
    }
};

String WriteScratchFile(const char* fileName, const char* content) {
    uint32_t systemError = 0;
    const String directory = NormalizePath(String("ConfigurationScratch"));
    CreateDirectories(directory, systemError);
    const String path = JoinPath(directory, String(fileName));
    WriteWholeFile(path, String(content), systemError);
    return path;
}

String SystemDriveLetter() {
    wchar_t windowsDirectory[MAX_PATH];
    const UINT length = GetSystemWindowsDirectoryW(windowsDirectory, MAX_PATH);
    if (length == 0) {
        return String("C");
    }
    return WideToUtf8(windowsDirectory, 1);
}

String WriteScratchTree(const char* relative, const char* content) {
    uint32_t systemError = 0;
    const String path = JoinPath(NormalizePath(String("ConfigurationScratch")), String(relative));
    CreateDirectories(ParentOf(path), systemError);
    WriteWholeFile(path, String(content), systemError);
    return path;
}

String OtherDrive() {
    if (SystemDriveLetter() != String("D")) {
        return String("D");
    }
    return String("E");
}

bool MakeConfigurationLink(const String& path, const String& target) {
    const WideString name(path);
    const WideString destination(target);
    const DWORD flags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (CreateSymbolicLinkW(name.Data(), destination.Data(), flags)) {
        return true;
    }
    const DWORD error = GetLastError();
    CHECK(error == ERROR_PRIVILEGE_NOT_HELD || error == ERROR_INVALID_PARAMETER || error == ERROR_ACCESS_DENIED);
    return false;
}

}  // namespace

TEST_CASE(ConfigurationFromFile) {
    const String path = WriteScratchFile(
        "ConfigurationFromFile.json",
        "{\"devecoHome\":\"F:/Tools/DevEco\",\"projectRoots\":[\"E:/Work\"],\"allowDeviceShell\":true,\"allowSystemDrive\":true}");
    FakeEnvironment environment;
    Configuration configuration;
    String problem;
    const bool loaded = LoadConfiguration(path, environment, configuration, problem);
    if (!loaded) {
        Testing::ReportFailure(__FILE__, __LINE__, problem.Data());
    }
    CHECK(loaded);
    CHECK_TEXT(configuration.devecoHome.Data(), "F:\\Tools\\DevEco");
    CHECK_TEXT(configuration.devecoHomeSource.Data(), "config");
    CHECK_TEXT(configuration.HdcPath().Data(), "F:\\Tools\\DevEco\\sdk\\default\\openharmony\\toolchains\\hdc.exe");
    CHECK(configuration.emulatorImageRoot.IsEmpty());
    CHECK(configuration.emulatorInstancePath.IsEmpty());
    CHECK(configuration.cacheRoot.IsEmpty());
    CHECK_INTEGER(configuration.projectRoots.Count(), 1u);
    if (configuration.projectRoots.Count() == 1) {
        CHECK_TEXT(configuration.projectRoots[0].Data(), "E:\\Work");
    }
    CHECK(configuration.allowSystemDrive);
    CHECK(configuration.allowDeviceShell);
    uint32_t systemError = 0;
    RemoveFile(path, systemError);
}

TEST_CASE(ConfigurationPrecedence) {
    const String path = WriteScratchFile("ConfigurationPrecedence.json", "{\"devecoHome\":\"F:/FromFile\"}");
    FakeEnvironment environment;
    environment.SetVariable("HARMONY_MCP_DEVECO_HOME", "F:/FromVariable");
    environment.registeredHome = String("F:/FromRegistry");
    Configuration configuration;
    String problem;

    CHECK(LoadConfiguration(path, environment, configuration, problem));
    CHECK_TEXT(configuration.devecoHome.Data(), "F:\\FromFile");
    CHECK_TEXT(configuration.devecoHomeSource.Data(), "config");

    CHECK(LoadConfiguration(String(), environment, configuration, problem));
    CHECK_TEXT(configuration.devecoHome.Data(), "F:\\FromVariable");
    CHECK_TEXT(configuration.devecoHomeSource.Data(), "environment");

    FakeEnvironment withoutVariable;
    withoutVariable.registeredHome = String("F:/FromRegistry");
    CHECK(LoadConfiguration(String(), withoutVariable, configuration, problem));
    CHECK_TEXT(configuration.devecoHome.Data(), "F:\\FromRegistry");
    CHECK_TEXT(configuration.devecoHomeSource.Data(), "registry");

    FakeEnvironment emptyEnvironment;
    CHECK(LoadConfiguration(String(), emptyEnvironment, configuration, problem));
    CHECK(configuration.devecoHome.IsEmpty());
    CHECK(configuration.HdcPath().IsEmpty());

    uint32_t systemError = 0;
    RemoveFile(path, systemError);
}

TEST_CASE(ConfigurationRejectsExplicitEmptyRoots) {
    FakeEnvironment environment;
    environment.directory = "E:\\Work\\Default";
    environment.SetVariable("HARMONY_MCP_PROJECT_ROOTS", "E:\\Broader");
    Configuration configuration;
    String problem;
    const char* const invalid[] = {
        R"({"projectRoots":[]})",
        R"({"projectRoots":[""]})",
        R"({"projectRoots":["  "]})",
        R"({"projectRoots":["E:/One",""]})"
    };
    for (const char* contents : invalid) {
        const String path = WriteScratchFile("ConfigurationEmptyRoots.json", contents);
        CHECK(!LoadConfiguration(path, environment, configuration, problem));
        CHECK(problem.Contains("projectRoots"));
        uint32_t error = 0;
        CHECK(RemoveFile(path, error));
    }
    const String path = WriteScratchFile("ConfigurationMissingRoots.json", "{}");
    REQUIRE(LoadConfiguration(path, environment, configuration, problem));
    REQUIRE(configuration.projectRoots.Count() == 1);
    CHECK_TEXT(configuration.projectRoots[0].Data(), "E:\\Broader");
    uint32_t error = 0;
    CHECK(RemoveFile(path, error));
}

TEST_CASE(ConfigurationRootsFromVariable) {
    FakeEnvironment environment;
    environment.SetVariable("HARMONY_MCP_PROJECT_ROOTS", "E:\\One;;E:\\Two");
    Configuration configuration;
    String problem;
    REQUIRE(LoadConfiguration(String(), environment, configuration, problem));
    CHECK_INTEGER(configuration.projectRoots.Count(), 2u);
    if (configuration.projectRoots.Count() == 2) {
        CHECK_TEXT(configuration.projectRoots[0].Data(), "E:\\One");
        CHECK_TEXT(configuration.projectRoots[1].Data(), "E:\\Two");
    }
}

TEST_CASE(ConfigurationDefaultRoot) {
    FakeEnvironment environment;
    environment.directory = NormalizePath("ConfigurationScratch\\DefaultProject");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(environment.directory, error));
    Configuration configuration;
    String problem;
    REQUIRE(LoadConfiguration(String(), environment, configuration, problem));
    CHECK_INTEGER(configuration.projectRoots.Count(), 1u);
    if (configuration.projectRoots.Count() == 1) {
        CHECK_TEXT(configuration.projectRoots[0].Data(), environment.directory.Data());
    }

    FakeEnvironment rootEnvironment;
    rootEnvironment.directory = String("E:\\");
    REQUIRE(LoadConfiguration(String(), rootEnvironment, configuration, problem));
    CHECK_INTEGER(configuration.projectRoots.Count(), 0u);
}

TEST_CASE(ConfigurationBindsProjectAndCacheRoots) {
    const String scratch = NormalizePath("ConfigurationScratch\\Bindings");
    const String first = JoinPath(scratch, "first");
    const String second = JoinPath(scratch, "second");
    const String alias = JoinPath(scratch, "link");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(first, error));
    REQUIRE(CreateDirectories(second, error));
    if (!MakeConfigurationLink(alias, first)) {
        return;
    }
    FakeEnvironment environment;
    environment.SetVariable("HARMONY_MCP_PROJECT_ROOTS", alias.Data());
    environment.SetVariable("HARMONY_MCP_CACHE_ROOT", alias.Data());
    Configuration configuration;
    String problem;
    String resolved;
    const String config = WriteScratchFile("BoundRoots.json", R"({"allowSystemDrive":true})");
    REQUIRE(LoadConfiguration(config, environment, configuration, problem));
    CHECK(configuration.CheckWritePath(JoinPath(alias, "file.txt"), resolved, problem));
    CHECK(SamePath(resolved, JoinPath(first, "file.txt")));
    REQUIRE(RemoveEmptyDirectory(alias, error));
    REQUIRE(MakeConfigurationLink(alias, second));
    CHECK(!configuration.CheckReadPath(JoinPath(alias, "file.txt"), resolved, problem));
    CHECK(!configuration.CheckWritePath(JoinPath(second, "file.txt"), resolved, problem));
    CHECK(!configuration.PrepareCacheDirectory("lint", resolved, problem));
    CHECK(!DirectoryExists(JoinPath(second, "lint")));
    CHECK(RemoveEmptyDirectory(alias, error));
    CHECK(RemoveFile(config, error));
}

TEST_CASE(ConfigurationDefaultRejectsRedirectedSystemRoot) {
    const String root = NormalizePath("ConfigurationScratch\\FakeWindows");
    const String child = JoinPath(root, "System");
    const String alias = NormalizePath("ConfigurationScratch\\AliasOfSystem");
    uint32_t error = 0;
    REQUIRE(CreateDirectories(child, error));
    FakeEnvironment environment;
    environment.SetVariable("SystemRoot", root.Data());
    environment.directory = child;
    Configuration configuration;
    String problem;
    REQUIRE(LoadConfiguration(String(), environment, configuration, problem));
    CHECK(configuration.projectRoots.IsEmpty());
    if (!MakeConfigurationLink(alias, child)) {
        return;
    }
    environment.directory = alias;
    CHECK(LoadConfiguration(String(), environment, configuration, problem));
    CHECK(configuration.projectRoots.IsEmpty());
    CHECK(RemoveEmptyDirectory(alias, error));
}

TEST_CASE(ProtectedOutputRechecksBeforeCreatingOrWriting) {
    const String root = NormalizePath("ConfigurationScratch\\Output");
    const String folder = JoinPath(root, "shots");
    const String other = JoinPath(root, "other");
    const String file = JoinPath(folder, "image.jpg");
    Configuration configuration;
    configuration.projectRoots.Push(root);
    configuration.allowSystemDrive = true;
    String resolved;
    String problem;
    uint32_t error = 0;
    REQUIRE(CreateDirectories(other, error));
    REQUIRE(configuration.CheckWritePath(file, resolved, problem));
    if (MakeConfigurationLink(folder, other)) {
        ProtectedOutputDirectory redirected;
        CHECK(!redirected.Open(configuration, ParentOf(resolved), problem));
        CHECK(!FileExists(JoinPath(other, "image.jpg")));
        REQUIRE(RemoveEmptyDirectory(folder, error));
    }
    {
        ProtectedOutputDirectory output;
        REQUIRE(output.Open(configuration, folder, problem));
        CHECK(!MovePath(folder, JoinPath(root, "moved"), error, false));
        REQUIRE(output.Write(resolved, "first", false, problem));
        CHECK(!output.Write(resolved, "conflict", false, problem));
        CHECK(!output.Write(JoinPath(other, "image.jpg"), "other", true, problem));
        REQUIRE(output.Write(resolved, "second", true, problem));
    }
    String content;
    REQUIRE(ReadWholeFile(file, 32, content, error));
    CHECK_TEXT(content.Data(), "second");
    CHECK(RemoveFile(file, error));
    CHECK(RemoveEmptyDirectory(folder, error));
}

TEST_CASE(ConfigurationRejectsBadFile) {
    FakeEnvironment environment;
    String problem;

    String path = WriteScratchFile("ConfigurationBad1.json", "{");
    Configuration configuration;
    CHECK(!LoadConfiguration(path, environment, configuration, problem));
    CHECK(!problem.IsEmpty());
    uint32_t systemError = 0;
    RemoveFile(path, systemError);

    path = WriteScratchFile("ConfigurationBad2.json", "[]");
    CHECK(!LoadConfiguration(path, environment, configuration, problem));
    CHECK(!problem.IsEmpty());
    RemoveFile(path, systemError);

    path = WriteScratchFile("ConfigurationBad3.json", "{\"unknown\":1}");
    CHECK(!LoadConfiguration(path, environment, configuration, problem));
    CHECK(!problem.IsEmpty());
    CHECK_TEXT(problem.Data(), "Unknown configuration entry: unknown");
    RemoveFile(path, systemError);

    path = WriteScratchFile("ConfigurationBad4.json", "{\"projectRoots\":\"E:/a\"}");
    CHECK(!LoadConfiguration(path, environment, configuration, problem));
    CHECK(!problem.IsEmpty());
    CHECK_TEXT(problem.Data(), "Configuration entry projectRoots has the wrong type");
    RemoveFile(path, systemError);

    path = WriteScratchFile("ConfigurationBad5.json", "{\"cacheRoot\":\"relative\"}");
    CHECK(!LoadConfiguration(path, environment, configuration, problem));
    CHECK(!problem.IsEmpty());
    CHECK_TEXT(problem.Data(), "Configuration entry cacheRoot must be an absolute path: relative");
    RemoveFile(path, systemError);

    CHECK(!LoadConfiguration(String("ConfigurationScratch\\DoesNotExist.json"), environment, configuration, problem));
    CHECK(!problem.IsEmpty());
}

TEST_CASE(ConfigurationSystemDrive) {
    const String cacheText = SystemDriveLetter() + String(":/HarmonyCache");
    String json("{\"cacheRoot\":\"");
    json.Append(cacheText);
    json.Append("\"}");
    const String path = WriteScratchFile("ConfigurationSystemDrive.json", json.Data());
    FakeEnvironment environment;
    Configuration configuration;
    String problem;

    CHECK(!LoadConfiguration(path, environment, configuration, problem));
    CHECK(!problem.IsEmpty());

    String allowedJson("{\"cacheRoot\":\"");
    allowedJson.Append(cacheText);
    allowedJson.Append("\",\"allowSystemDrive\":true}");
    uint32_t systemError = 0;
    WriteWholeFile(path, allowedJson, systemError);
    CHECK(LoadConfiguration(path, environment, configuration, problem));
    CHECK(configuration.allowSystemDrive);
    RemoveFile(path, systemError);
}

TEST_CASE(ConfigurationCheckPaths) {
    uint32_t systemError = 0;
    const String root = NormalizePath(String("ConfigurationScratch"));
    CreateDirectories(root, systemError);
    Configuration configuration;
    configuration.projectRoots.Push(root);
    configuration.allowSystemDrive = true;

    String resolvedPath;
    String problem;
    CHECK(configuration.CheckReadPath(JoinPath(root, String("new\\file.txt")), resolvedPath, problem));
    CHECK(!resolvedPath.IsEmpty());
    CHECK(configuration.CheckWritePath(JoinPath(root, String("new\\file.txt")), resolvedPath, problem));
    CHECK(!resolvedPath.IsEmpty());

    CHECK(!configuration.CheckReadPath(JoinPath(root, String("..\\other.txt")), resolvedPath, problem));
    CHECK(resolvedPath.IsEmpty());
    CHECK(!configuration.CheckWritePath(JoinPath(root, String("..\\other.txt")), resolvedPath, problem));
    CHECK(resolvedPath.IsEmpty());

    CHECK(!configuration.CheckReadPath(String("relative.txt"), resolvedPath, problem));
    CHECK(resolvedPath.IsEmpty());
    CHECK(!configuration.CheckWritePath(String("relative.txt"), resolvedPath, problem));
    CHECK(resolvedPath.IsEmpty());

    CHECK(!configuration.CheckReadPath(String("C:\\Windows\\win.ini"), resolvedPath, problem));
    CHECK(resolvedPath.IsEmpty());
    CHECK(!configuration.CheckWritePath(String("C:\\Windows\\win.ini"), resolvedPath, problem));
    CHECK(resolvedPath.IsEmpty());
}

TEST_CASE(ConfigurationFromDevecoProperties) {
    const String other = OtherDrive();
    String deviceManagerXml("<component name=\"ProjectManager\">\n");
    deviceManagerXml.Append("  <option name=\"imageDeployPath\" value=\"");
    deviceManagerXml.Append(other);
    deviceManagerXml.Append(":/Images\" />\n  <option name=\"openharmonyDeployPath\" value=\"");
    deviceManagerXml.Append(other);
    deviceManagerXml.Append(":/A &amp; B\" />\n</component>\n");
    const String deviceManagerPath = WriteScratchTree("Deveco1/config/options/deviceManager.xml", deviceManagerXml.Data());
    REQUIRE(FileExists(deviceManagerPath));

    const String configDirectory = ParentOf(ParentOf(deviceManagerPath)).Replace(String("\\"), String("/"));
    String propertiesText("# DevEco Studio properties\n! another comment\nidea.config.path=");
    propertiesText.Append(configDirectory);
    propertiesText.Append("\n");
    const String propertiesPath = WriteScratchTree("Deveco1/idea.properties", propertiesText.Data());
    REQUIRE(FileExists(propertiesPath));

    FakeEnvironment environment;
    environment.SetVariable("DEVECOSTUDIO_PROPERTIES", propertiesPath.Data());
    Configuration configuration;
    String problem;
    REQUIRE(LoadConfiguration(String(), environment, configuration, problem));
    const String expectedImageRoot = other + String(":\\Images");
    const String expectedInstancePath = other + String(":\\A & B");
    CHECK_TEXT(configuration.emulatorImageRoot.Data(), expectedImageRoot.Data());
    CHECK_TEXT(configuration.emulatorInstancePath.Data(), expectedInstancePath.Data());
}

TEST_CASE(ConfigurationFromDevecoDefault) {
    const String other = OtherDrive();
    const String productInfoPath = WriteScratchTree("Deveco2/Home/product-info.json", "{\"dataDirectoryName\":\"DevEcoStudio26.0\"}");
    REQUIRE(FileExists(productInfoPath));
    String deviceManagerXml("<component name=\"ProjectManager\">\n");
    deviceManagerXml.Append("  <option name=\"imageDeployPath\" value=\"");
    deviceManagerXml.Append(other);
    deviceManagerXml.Append(":/Images\" />\n  <option name=\"openharmonyDeployPath\" value=\"");
    deviceManagerXml.Append(other);
    deviceManagerXml.Append(":/Deployed\" />\n</component>\n");
    const String deviceManagerPath =
        WriteScratchTree("Deveco2/Roaming/Huawei/DevEcoStudio26.0/options/deviceManager.xml", deviceManagerXml.Data());
    REQUIRE(FileExists(deviceManagerPath));

    const String scratch = NormalizePath(String("ConfigurationScratch"));
    const String devecoHome = JoinPath(scratch, String("Deveco2\\Home"));
    const String applicationData = JoinPath(scratch, String("Deveco2\\Roaming"));
    FakeEnvironment environment;
    environment.SetVariable("HARMONY_MCP_DEVECO_HOME", devecoHome.Data());
    environment.SetVariable("APPDATA", applicationData.Data());
    Configuration configuration;
    String problem;
    REQUIRE(LoadConfiguration(String(), environment, configuration, problem));
    const String expectedImageRoot = other + String(":\\Images");
    const String expectedInstancePath = other + String(":\\Deployed");
    CHECK_TEXT(configuration.emulatorImageRoot.Data(), expectedImageRoot.Data());
    CHECK_TEXT(configuration.emulatorInstancePath.Data(), expectedInstancePath.Data());
}

TEST_CASE(ConfigurationDevecoSettingsAreOptional) {
    const String other = OtherDrive();
    String deviceManagerXml("<component name=\"ProjectManager\">\n");
    deviceManagerXml.Append("  <option name=\"imageDeployPath\" value=\"");
    deviceManagerXml.Append(other);
    deviceManagerXml.Append(":/Images\" />\n  <option name=\"openharmonyDeployPath\" value=\"");
    deviceManagerXml.Append(other);
    deviceManagerXml.Append(":/Deployed\" />\n</component>\n");
    const String deviceManagerPath = WriteScratchTree("Deveco1/config/options/deviceManager.xml", deviceManagerXml.Data());
    const String configDirectory = ParentOf(ParentOf(deviceManagerPath)).Replace(String("\\"), String("/"));
    String propertiesText("idea.config.path=");
    propertiesText.Append(configDirectory);
    propertiesText.Append("\n");
    const String propertiesPath = WriteScratchTree("Deveco1/idea.properties", propertiesText.Data());
    REQUIRE(FileExists(propertiesPath));

    FakeEnvironment environment;
    environment.SetVariable("DEVECOSTUDIO_PROPERTIES", propertiesPath.Data());
    const String configuredImageRoot = other + String(":\\Mine");
    environment.SetVariable("HARMONY_MCP_IMAGE_ROOT", configuredImageRoot.Data());
    Configuration configuration;
    String problem;
    REQUIRE(LoadConfiguration(String(), environment, configuration, problem));
    const String expectedInstancePath = other + String(":\\Deployed");
    CHECK_TEXT(configuration.emulatorImageRoot.Data(), configuredImageRoot.Data());
    CHECK_TEXT(configuration.emulatorInstancePath.Data(), expectedInstancePath.Data());

    const String systemDrive = SystemDriveLetter();
    String systemXml("<component name=\"ProjectManager\">\n");
    systemXml.Append("  <option name=\"imageDeployPath\" value=\"");
    systemXml.Append(systemDrive);
    systemXml.Append(":/Images\" />\n  <option name=\"openharmonyDeployPath\" value=\"");
    systemXml.Append(systemDrive);
    systemXml.Append(":/Deployed\" />\n</component>\n");
    const String systemDeviceManager = WriteScratchTree("Deveco3/config/options/deviceManager.xml", systemXml.Data());
    const String systemConfigDirectory = ParentOf(ParentOf(systemDeviceManager)).Replace(String("\\"), String("/"));
    String systemProperties("idea.config.path=");
    systemProperties.Append(systemConfigDirectory);
    systemProperties.Append("\n");
    const String systemPropertiesPath = WriteScratchTree("Deveco3/idea.properties", systemProperties.Data());
    REQUIRE(FileExists(systemPropertiesPath));

    FakeEnvironment systemEnvironment;
    systemEnvironment.SetVariable("DEVECOSTUDIO_PROPERTIES", systemPropertiesPath.Data());
    CHECK(LoadConfiguration(String(), systemEnvironment, configuration, problem));
    CHECK(configuration.emulatorImageRoot.IsEmpty());
    CHECK(configuration.emulatorInstancePath.IsEmpty());

    FakeEnvironment missingEnvironment;
    missingEnvironment.SetVariable("DEVECOSTUDIO_PROPERTIES", "ConfigurationScratch\\DoesNotExist.properties");
    CHECK(LoadConfiguration(String(), missingEnvironment, configuration, problem));
    CHECK(configuration.emulatorImageRoot.IsEmpty());
    CHECK(configuration.emulatorInstancePath.IsEmpty());
}

TEST_CASE(ConfigurationSystemEnvironment) {
    SystemEnvironment environment;
    CHECK(!environment.Variable(String("SystemRoot")).IsEmpty());
    CHECK(!environment.CurrentDirectory().IsEmpty());
    CHECK(environment.Variable(String("HARMONY_MCP_NOT_SET_ANYWHERE")).IsEmpty());
    const String registeredHome = environment.RegisteredDevecoHome();
    CHECK(registeredHome.IsEmpty() || FileExists(JoinPath(registeredHome, String("sdk\\default\\openharmony\\toolchains\\hdc.exe"))));
}

}  // namespace HarmonyMcp
