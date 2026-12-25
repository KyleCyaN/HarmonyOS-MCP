#include "TestFramework.h"

#include "FakeDeveco.h"
#include "ToolTestSupport.h"
#include "Tools/ProjectCreateTool.h"
#include "Adapters/ProjectModel.h"
#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

String NewProjectDirectory(FakeDeveco& fake, char suffix) {
    return JoinPath(fake.Settings().projectRoots[0],
                    String::Format("New%llu%c", static_cast<unsigned long long>(GetTickCount64()), suffix));
}

// moreMembers: text of a JSON object with further members.
String CreateArguments(const String& directory, const char* name, const char* bundleName, const char* moreMembers) {
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("directory"), directory);
    arguments.SetText(String("name"), String(name));
    arguments.SetText(String("bundleName"), String(bundleName));
    JsonValue more;
    JsonParseError parseError;
    if (ParseJson(String(moreMembers), more, parseError)) {
        for (size_t i = 0; i < more.Count(); ++i) {
            const JsonMember& member = more.MemberAt(i);
            arguments.Set(member.name, member.value);
        }
    }
    return arguments.Serialize();
}

}  // namespace

TEST_CASE(CreateIcon) {
    const String image = MakeIconImage();
    CHECK_INTEGER(image.Length(), 6134u);
    CHECK(image[1] == 'P');
    CHECK(image[2] == 'N');
    CHECK(image[3] == 'G');
    const unsigned char expectedTail[] = {0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    const size_t tailStart = image.Length() - sizeof(expectedTail);
    for (size_t i = 0; i < sizeof(expectedTail); ++i) {
        CHECK(static_cast<unsigned char>(image[tailStart + i]) == expectedTail[i]);
    }
}

TEST_CASE(CreateArkTsProject) {
    FakeDeveco fake("ProjectCreateArkTs");
    REQUIRE(fake.IsReady());
    const String directory = NewProjectDirectory(fake, 'a');
    const String arguments = CreateArguments(directory, "My App", "com.example.myapp", "{}");
    const ToolResult result = CallTool(CreateProjectCreateTool(), arguments.Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());

    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    CHECK_TEXT(project.bundleName.Data(), "com.example.myapp");
    REQUIRE(project.products.Count() == 1);
    CHECK_TEXT(project.products[0].compatibleSdkVersion.Data(), "5.0.5(17)");
    CHECK_TEXT(project.modelVersion.Data(), "5.0.5");
    CHECK_INTEGER(project.modules.Count(), 1u);
    REQUIRE(project.modules.Count() == 1);
    CHECK_TEXT(project.modules[0].name.Data(), "entry");
    CHECK_INTEGER(project.modules[0].deviceTypes.Count(), 2u);
    bool hasPhone = false;
    bool hasComputer = false;
    for (size_t i = 0; i < project.modules[0].deviceTypes.Count(); ++i) {
        if (project.modules[0].deviceTypes[i] == String("phone")) {
            hasPhone = true;
        }
        if (project.modules[0].deviceTypes[i] == String("2in1")) {
            hasComputer = true;
        }
    }
    CHECK(hasPhone);
    CHECK(hasComputer);
    CHECK(!project.modules[0].hasNativeCode);

    String indexText;
    uint32_t systemError = 0;
    const String indexPath = JoinPath(directory, String("entry/src/main/ets/pages/Index.ets"));
    REQUIRE(ReadWholeFile(indexPath, 1024 * 1024, indexText, systemError));
    CHECK(indexText.Contains(String("Text('My App')")));
    CHECK(!indexText.Contains(String("@NAME@")));

    String stringText;
    const String stringPath = JoinPath(directory, String("AppScope/resources/base/element/string.json"));
    REQUIRE(ReadWholeFile(stringPath, 1024 * 1024, stringText, systemError));
    CHECK(!stringText.Contains(String("@NAME@")));
}

TEST_CASE(CreateNativeProject) {
    FakeDeveco fake("ProjectCreateNative");
    REQUIRE(fake.IsReady());
    const String directory = NewProjectDirectory(fake, 'b');
    const String arguments = CreateArguments(directory, "Native App", "com.example.myapp",
                                             "{\"template\":\"native\",\"deviceTypes\":[\"2in1\",\"2in1\"]}");
    const ToolResult result = CallTool(CreateProjectCreateTool(), arguments.Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());

    ProjectModel project;
    String problem;
    REQUIRE(LoadProject(directory, project, problem));
    CHECK_INTEGER(project.modules.Count(), 1u);
    REQUIRE(project.modules.Count() == 1);
    CHECK(project.modules[0].hasNativeCode);
    CHECK_INTEGER(project.modules[0].nativeArchitectures.Count(), 2u);
    CHECK_INTEGER(project.modules[0].deviceTypes.Count(), 1u);
    CHECK(FileExists(JoinPath(directory, String("entry/src/main/cpp/NativeEntry.cpp"))));
}

TEST_CASE(CreateRefusesDirectory) {
    FakeDeveco fake("ProjectCreateRefuses");
    REQUIRE(fake.IsReady());
    const String directory = NewProjectDirectory(fake, 'c');
    const String arguments = CreateArguments(directory, "My App", "com.example.myapp", "{}");
    const ToolResult firstResult = CallTool(CreateProjectCreateTool(), arguments.Data(), &fake.Settings(), nullptr);
    REQUIRE(!firstResult.IsError());
    const ToolResult secondResult = CallTool(CreateProjectCreateTool(), arguments.Data(), &fake.Settings(), nullptr);
    CHECK(secondResult.IsError());
    CHECK(TextOf(secondResult).StartsWith(String("The directory is not empty: ")));

    const String outsideArguments = CreateArguments(String("C:\\Windows\\x"), "My App", "com.example.myapp", "{}");
    const ToolResult outsideResult = CallTool(CreateProjectCreateTool(), outsideArguments.Data(), &fake.Settings(), nullptr);
    CHECK(outsideResult.IsError());
    CHECK(TextOf(outsideResult).Contains(String("outside of the allowed project directories")));
}

TEST_CASE(CreateChecksNames) {
    FakeDeveco fake("ProjectCreateNames");
    REQUIRE(fake.IsReady());
    const String directory = NewProjectDirectory(fake, 'd');

    const String shortBundleArguments = CreateArguments(directory, "My App", "com.exampleapp", "{}");
    const ToolResult shortBundleResult = CallTool(CreateProjectCreateTool(), shortBundleArguments.Data(), &fake.Settings(), nullptr);
    CHECK(shortBundleResult.IsError());
    CHECK(TextOf(shortBundleResult).StartsWith(String("bundleName must have")));

    const String digitBundleArguments = CreateArguments(directory, "My App", "com.example.1app", "{}");
    const ToolResult digitBundleResult = CallTool(CreateProjectCreateTool(), digitBundleArguments.Data(), &fake.Settings(), nullptr);
    CHECK(digitBundleResult.IsError());
    CHECK(TextOf(digitBundleResult).StartsWith(String("bundleName must have")));

    const String quoteNameArguments = CreateArguments(directory, "a\"b", "com.example.myapp", "{}");
    const ToolResult quoteNameResult = CallTool(CreateProjectCreateTool(), quoteNameArguments.Data(), &fake.Settings(), nullptr);
    CHECK(quoteNameResult.IsError());
    CHECK_TEXT(TextOf(quoteNameResult).Data(), "The name contains a character that is not allowed.");

    const String sdkArguments = CreateArguments(directory, "My App", "com.example.myapp", "{\"compatibleSdkVersion\":\"x\"}");
    const ToolResult sdkResult = CallTool(CreateProjectCreateTool(), sdkArguments.Data(), &fake.Settings(), nullptr);
    CHECK(sdkResult.IsError());
    CHECK_TEXT(TextOf(sdkResult).Data(), "compatibleSdkVersion must look like 5.0.5(17).");
}

TEST_CASE(CreateEscapesName) {
    FakeDeveco fake("ProjectCreateEscapes");
    REQUIRE(fake.IsReady());
    const String directory = NewProjectDirectory(fake, 'e');
    const String arguments = CreateArguments(directory, "It's", "com.example.myapp", "{}");
    const ToolResult result = CallTool(CreateProjectCreateTool(), arguments.Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());

    String indexText;
    uint32_t systemError = 0;
    const String indexPath = JoinPath(directory, String("entry/src/main/ets/pages/Index.ets"));
    REQUIRE(ReadWholeFile(indexPath, 1024 * 1024, indexText, systemError));
    CHECK(indexText.Contains(String("Text('It\\'s')")));
}

}  // namespace HarmonyMcp
