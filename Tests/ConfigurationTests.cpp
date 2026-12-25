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
    environment.directory = String("E:\\Work\\App");
    Configuration configuration;
    String problem;
    REQUIRE(LoadConfiguration(String(), environment, configuration, problem));
    CHECK_INTEGER(configuration.projectRoots.Count(), 1u);
    if (configuration.projectRoots.Count() == 1) {
        CHECK_TEXT(configuration.projectRoots[0].Data(), "E:\\Work\\App");
    }

    FakeEnvironment rootEnvironment;
    rootEnvironment.directory = String("E:\\");
    REQUIRE(LoadConfiguration(String(), rootEnvironment, configuration, problem));
    CHECK_INTEGER(configuration.projectRoots.Count(), 0u);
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
