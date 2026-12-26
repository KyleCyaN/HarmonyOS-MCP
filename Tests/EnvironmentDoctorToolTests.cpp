#include "TestFramework.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Mcp/Tool.h"
#include "Tools/EnvironmentDoctorTool.h"

namespace HarmonyMcp {

namespace {

const JsonValue* FindCheck(const JsonValue& report, const char* name) {
    const JsonValue* checks = report.Find(String("checks"));
    if (checks == nullptr) {
        return nullptr;
    }
    for (size_t i = 0; i < checks->Count(); ++i) {
        const JsonValue& check = checks->ItemAt(i);
        if (check.GetText("name") == String(name)) {
            return &check;
        }
    }
    return nullptr;
}

Configuration HealthyConfiguration() {
    Configuration configuration;
    configuration.devecoHome = "F:\\DevEco";
    configuration.devecoHomeSource = "config";
    configuration.projectRoots.Push(String("E:\\Work"));
    configuration.emulatorImageRoot = "F:\\Images";
    return configuration;
}

DoctorFacts HealthyFacts() {
    DoctorFacts facts;
    facts.sdkVersion = "26.0.1.130";
    facts.sdkApiVersion = "26";
    facts.hdcVersion = "Ver: 3.2.0f";
    facts.hypervisorPresent = true;
    facts.imageRoot = "F:\\Images";
    facts.installedImages.Push(String("HarmonyOS-7.0.0\\phone_all_x86"));
    facts.freeBytesKnown = true;
    facts.freeBytes = static_cast<uint64_t>(100) * 1024 * 1024 * 1024;
    return facts;
}

class EmptyEnvironment : public ConfigurationEnvironment {
public:
    String Variable(const String& name) const override {
        (void)name;
        return String();
    }
    String RegisteredDevecoHome() const override {
        return String();
    }
    String CurrentDirectory() const override {
        return String();
    }
};

}  // namespace

TEST_CASE(DoctorHealthy) {
    const Configuration configuration = HealthyConfiguration();
    const DoctorFacts facts = HealthyFacts();
    const JsonValue report = BuildDoctorReport(configuration, facts);

    CHECK_TEXT(report.GetText("status").Data(), "ok");
    const JsonValue* checks = report.Find(String("checks"));
    REQUIRE(checks != nullptr);
    CHECK_INTEGER(checks->Count(), 9);

    const JsonValue* sdkCheck = FindCheck(report, "sdk");
    REQUIRE(sdkCheck != nullptr);
    CHECK_TEXT(sdkCheck->GetText("message").Data(), "HarmonyOS SDK 26.0.1.130, API 26");

    const JsonValue* hdcCheck = FindCheck(report, "hdc");
    REQUIRE(hdcCheck != nullptr);
    CHECK_TEXT(hdcCheck->GetText("message").Data(), "hdc 3.2.0f");

    const JsonValue* diskCheck = FindCheck(report, "disk_space");
    REQUIRE(diskCheck != nullptr);
    CHECK_TEXT(diskCheck->GetText("message").Data(), "100 GB are free on the drive of F:\\Images.");

    const JsonValue* studioCheck = FindCheck(report, "deveco_studio");
    REQUIRE(studioCheck != nullptr);
    CHECK(studioCheck->Find(String("advice")) == nullptr);
}

TEST_CASE(DoctorWithoutDeveco) {
    const Configuration configuration;
    const DoctorFacts facts;
    const JsonValue report = BuildDoctorReport(configuration, facts);

    CHECK_TEXT(report.GetText("status").Data(), "error");

    const JsonValue* studioCheck = FindCheck(report, "deveco_studio");
    REQUIRE(studioCheck != nullptr);
    CHECK_TEXT(studioCheck->GetText("status").Data(), "error");
    CHECK(studioCheck->Find(String("advice")) != nullptr);

    CHECK(FindCheck(report, "components") == nullptr);
    CHECK(FindCheck(report, "sdk") == nullptr);
    CHECK(FindCheck(report, "hdc") == nullptr);
    CHECK(FindCheck(report, "disk_space") == nullptr);

    const JsonValue* imageCheck = FindCheck(report, "emulator_images");
    REQUIRE(imageCheck != nullptr);
    CHECK_TEXT(imageCheck->GetText("message").Data(), "No emulator image directory is known.");

    const JsonValue* rootsCheck = FindCheck(report, "project_roots");
    REQUIRE(rootsCheck != nullptr);
    CHECK_TEXT(rootsCheck->GetText("status").Data(), "warning");
}

TEST_CASE(DoctorWarnings) {
    const Configuration configuration = HealthyConfiguration();
    DoctorFacts facts = HealthyFacts();
    facts.hypervisorPresent = false;
    facts.installedImages.Clear();
    facts.freeBytes = static_cast<uint64_t>(5) * 1024 * 1024 * 1024;
    facts.systemDriveFolders.Push(String("C:\\Data"));
    const JsonValue report = BuildDoctorReport(configuration, facts);

    CHECK_TEXT(report.GetText("status").Data(), "warning");

    const JsonValue* virtualizationCheck = FindCheck(report, "virtualization");
    REQUIRE(virtualizationCheck != nullptr);
    CHECK_TEXT(virtualizationCheck->GetText("status").Data(), "warning");

    const JsonValue* imageCheck = FindCheck(report, "emulator_images");
    REQUIRE(imageCheck != nullptr);
    CHECK_TEXT(imageCheck->GetText("status").Data(), "warning");

    const JsonValue* diskCheck = FindCheck(report, "disk_space");
    REQUIRE(diskCheck != nullptr);
    CHECK_TEXT(diskCheck->GetText("status").Data(), "warning");

    const JsonValue* systemDriveCheck = FindCheck(report, "system_drive");
    REQUIRE(systemDriveCheck != nullptr);
    CHECK_TEXT(systemDriveCheck->GetText("status").Data(), "warning");
    CHECK_TEXT(systemDriveCheck->GetText("message").Data(), "HarmonyOS data is on the system drive: C:\\Data");
}

TEST_CASE(DoctorMissingComponent) {
    const Configuration configuration = HealthyConfiguration();
    DoctorFacts facts = HealthyFacts();
    facts.missingComponents.Push(String("hdc: F:\\x\\hdc.exe"));
    const JsonValue report = BuildDoctorReport(configuration, facts);

    CHECK_TEXT(report.GetText("status").Data(), "error");

    const JsonValue* componentsCheck = FindCheck(report, "components");
    REQUIRE(componentsCheck != nullptr);
    CHECK_TEXT(componentsCheck->GetText("message").Data(), "Missing: hdc: F:\\x\\hdc.exe");
}

TEST_CASE(DoctorAllowsSystemDrive) {
    Configuration configuration = HealthyConfiguration();
    configuration.allowSystemDrive = true;
    DoctorFacts facts = HealthyFacts();
    facts.systemDriveFolders.Push(String("C:\\Data"));
    const JsonValue report = BuildDoctorReport(configuration, facts);

    CHECK(FindCheck(report, "system_drive") == nullptr);
    CHECK_TEXT(report.GetText("status").Data(), "ok");
}

TEST_CASE(DoctorFindsImages) {
    const String scratchRoot = NormalizePath(String("DoctorScratch"));
    const String imageRoot = JoinPath(scratchRoot, String("system-image"));
    const String versionDirectory = JoinPath(imageRoot, String("HarmonyOS-9"));
    const String imageDirectory = JoinPath(versionDirectory, String("phone_all_x86"));

    uint32_t systemError = 0;
    REQUIRE(CreateDirectories(imageDirectory, systemError));

    Configuration configuration;
    configuration.emulatorImageRoot = scratchRoot;

    EmptyEnvironment environment;
    const String metadata = JoinPath(imageDirectory, "sdk-pkg.json");
    const String systemImage = JoinPath(imageDirectory, "system.img");
    const String vendor = JoinPath(imageDirectory, "vendor.img");
    const String userdata = JoinPath(imageDirectory, "userdata.img");
    const DoctorFacts empty = CollectDoctorFacts(configuration, environment, nullptr);
    CHECK(empty.installedImages.IsEmpty());
    CHECK_INTEGER(empty.incompleteImages.Count(), 1);
    const JsonValue report = BuildDoctorReport(configuration, empty);
    const JsonValue* check = FindCheck(report, "emulator_images");
    REQUIRE(check != nullptr);
    CHECK_TEXT(check->GetText("status").Data(), "warning");
    REQUIRE(WriteWholeFile(metadata, R"({"data":{"version":"9.0.0","path":"system-image,HarmonyOS-9,phone_all_x86"}})", systemError));
    REQUIRE(WriteWholeFile(systemImage, "system", systemError));
    REQUIRE(WriteWholeFile(vendor, "vendor", systemError));
    REQUIRE(WriteWholeFile(userdata, "", systemError));
    CHECK(CollectDoctorFacts(configuration, environment, nullptr).installedImages.IsEmpty());
    REQUIRE(WriteWholeFile(userdata, "userdata", systemError));
    const DoctorFacts facts = CollectDoctorFacts(configuration, environment, nullptr);
    REQUIRE(facts.installedImages.Count() == 1);
    CHECK_TEXT(facts.installedImages[0].Data(), "HarmonyOS-9\\phone_all_x86");
    CHECK(facts.freeBytesKnown);
    CHECK(facts.missingComponents.IsEmpty());

    REQUIRE(WriteWholeFile(metadata, "{}", systemError));
    CHECK(CollectDoctorFacts(configuration, environment, nullptr).installedImages.IsEmpty());
    RemoveFile(metadata, systemError);
    RemoveFile(systemImage, systemError);
    RemoveFile(vendor, systemError);
    RemoveFile(userdata, systemError);
    RemoveEmptyDirectory(imageDirectory, systemError);
    RemoveEmptyDirectory(versionDirectory, systemError);
    RemoveEmptyDirectory(imageRoot, systemError);
    RemoveEmptyDirectory(scratchRoot, systemError);
}

TEST_CASE(DoctorToolRuns) {
    const OwnedPointer<Tool> tool = CreateEnvironmentDoctorTool();
    REQUIRE(tool);

    ToolContext missingContext;
    const ToolResult missingResult = tool->Execute(JsonValue::NewObject(), missingContext);
    CHECK(missingResult.IsError());

    const Configuration configuration;
    ToolContext context;
    context.configuration = &configuration;
    const ToolResult result = tool->Execute(JsonValue::NewObject(), context);
    CHECK(!result.IsError());

    const JsonValue json = result.ToJson();
    const JsonValue* structured = json.Find(String("structuredContent"));
    REQUIRE(structured != nullptr);
    CHECK(structured->Find(String("status")) != nullptr);
}

}  // namespace HarmonyMcp
