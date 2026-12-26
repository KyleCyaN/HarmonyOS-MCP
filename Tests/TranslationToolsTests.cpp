#include "TestFramework.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Core/WideString.h"
#include "Tools/TranslationTools.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

bool WriteProjectFile(const String& path, const String& content) {
    uint32_t systemError = 0;
    if (!CreateDirectories(ParentOf(path), systemError)) {
        return false;
    }
    return WriteWholeFile(path, content, systemError);
}

bool PrepareTranslationProject(FakeDeveco& fake, const char* directoryName, String& project) {
    project = CreateSampleProject(fake, directoryName);
    if (project.IsEmpty()) {
        return false;
    }
    const String entryDirectory = JoinPath(project, String("entry"));
    const String baseFile = JoinPath(entryDirectory, String("src\\main\\resources\\base\\element\\string.json"));
    const String chineseFile = JoinPath(entryDirectory, String("src\\main\\resources\\zh_CN\\element\\string.json"));
    const String sourceFile = JoinPath(entryDirectory, String("src\\main\\ets\\pages\\Index.ets"));
    return WriteProjectFile(
               baseFile,
               String("{\"string\":[{\"name\":\"hello\",\"value\":\"Hello %s\"},{\"name\":\"bye\",\"value\":\"Bye\"}]}")) &&
        WriteProjectFile(chineseFile, String("{\"string\":[{\"name\":\"hello\",\"value\":\"\xE4\xBD\xA0\xE5\xA5\xBD\"},"
                                             "{\"name\":\"extra\",\"value\":\"\xE5\xA4\x9A\"}]}")) &&
        WriteProjectFile(sourceFile, String("Text('Hello')"));
}

String CheckArguments(const String& project, const Array<String>& languages, bool checkSources, int64_t limit, bool includeLimit) {
    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("project"), project);
    JsonValue languageList = JsonValue::NewArray();
    for (size_t i = 0; i < languages.Count(); ++i) {
        languageList.Push(JsonValue::FromText(languages[i]));
    }
    arguments.Set(String("languages"), Move(languageList));
    arguments.SetBoolean(String("checkSources"), checkSources);
    if (includeLimit) {
        arguments.SetInteger(String("limit"), limit);
    }
    return arguments.Serialize();
}

const JsonValue* FindIssueOfKind(const JsonValue& issues, const char* moduleName, const char* kind) {
    for (size_t i = 0; i < issues.Count(); ++i) {
        const JsonValue& item = issues.ItemAt(i);
        if (item.GetText(String("module")) == String(moduleName) && item.GetText(String("kind")) == String(kind)) {
            return &item;
        }
    }
    return nullptr;
}

bool HasIssueOfKind(const JsonValue& issues, const char* moduleName, const char* kind) {
    for (size_t i = 0; i < issues.Count(); ++i) {
        const JsonValue& item = issues.ItemAt(i);
        if (item.GetText(String("module")) == String(moduleName) && item.GetText(String("kind")) == String(kind)) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE(I18nMissingDeclaredModule) {
    FakeDeveco fake("I18nMissingDeclaredModule");
    REQUIRE(fake.IsReady());
    String project;
    REQUIRE(PrepareTranslationProject(fake, "Modules", project));
    REQUIRE(WriteProjectFile(JoinPath(project, "build-profile.json5"),
        R"json({"modules":[{"name":"entry","srcPath":"./entry"},{"name":"library","srcPath":"./lib"}]})json"));
    Array<String> languages;
    languages.Push("zh_CN");
    const String args = CheckArguments(project, languages, false, 200, false);
    const ToolResult result = CallTool(CreateI18nCheckTool(), args.Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(!data.GetBoolean("scanComplete", true));
    CHECK_INTEGER(data.GetInteger("skippedDirectories"), 1);
    CHECK_INTEGER(data.GetInteger("readErrors"), 1);
    CHECK_INTEGER(data.GetInteger("scannedFiles"), 2);
    const JsonValue* counts = data.Find("counts");
    REQUIRE(counts != nullptr);
    CHECK_INTEGER(counts->GetInteger("unavailableModule"), 1);
    const JsonValue* issues = data.Find("issues");
    REQUIRE(issues != nullptr);
    const JsonValue* issue = FindIssueOfKind(*issues, "library", "unavailableModule");
    REQUIRE(issue != nullptr);
    const String path = JoinPath(project, "lib");
    CHECK(issue->GetText("file") == path);

    // No resource or ETS directory is required for an otherwise accessible module.
    uint32_t error = 0;
    REQUIRE(CreateDirectories(path, error));
    const String allArgs = CheckArguments(project, languages, true, 200, false);
    const ToolResult retry = CallTool(CreateI18nCheckTool(), allArgs.Data(), &fake.Settings(), nullptr);
    REQUIRE(!retry.IsError());
    const JsonValue complete = DataOf(retry);
    CHECK(complete.GetBoolean("scanComplete"));
    CHECK_INTEGER(complete.GetInteger("skippedDirectories"), 0);
    CHECK_INTEGER(complete.GetInteger("readErrors"), 0);
}

TEST_CASE(I18nCannotScanDirectoriesOccupiedByFiles) {
    FakeDeveco fake("I18nUnavailableDirectories");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    REQUIRE(WriteProjectFile(JoinPath(project, "AppScope/resources"), "file"));
    REQUIRE(WriteProjectFile(JoinPath(project, "entry/src/main/ets"), "file"));
    REQUIRE(WriteProjectFile(JoinPath(project, "entry/src/main/resources/base/element"), "file"));
    Array<String> languages;
    languages.Push("en_US");
    const bool sourceOptions[] = {false, true};
    for (const bool sources : sourceOptions) {
        const ToolResult result = CallTool(CreateI18nCheckTool(), CheckArguments(project, languages, sources, 200, false).Data(),
                                           &fake.Settings(), nullptr);
        REQUIRE(!result.IsError());
        const JsonValue data = DataOf(result);
        CHECK(!data.GetBoolean("scanComplete", true));
        CHECK_INTEGER(data.GetInteger("skippedDirectories"), sources ? 3 : 2);
        CHECK_INTEGER(data.GetInteger("readErrors"), sources ? 3 : 2);
    }
}

TEST_CASE(I18nSkipsRedirectedDirectories) {
    FakeDeveco fake("I18nRedirectedDirectories");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    const String other = JoinPath(fake.ScratchDirectory(), "Other");
    REQUIRE(WriteProjectFile(JoinPath(other, "Private.ets"), "Text('Private text')"));
    REQUIRE(WriteProjectFile(JoinPath(other, "string.json"), R"({"string":[{"name":"secret","value":"Private text"}]})"));
    REQUIRE(WriteProjectFile(JoinPath(other, "base/element/private.json"), "invalid"));
    uint32_t error = 0;
    REQUIRE(CreateDirectories(JoinPath(project, "entry/src/main/resources/base"), error));
    const char* paths[] = {"AppScope\\resources", "entry\\src\\main\\ets", "entry\\src\\main\\resources\\base\\element"};
    const DWORD flags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    for (const char* path : paths) {
        if (!CreateSymbolicLinkW(WideString(JoinPath(project, path)).Data(), WideString(other).Data(), flags)) {
            const DWORD status = GetLastError();
            CHECK(status == ERROR_PRIVILEGE_NOT_HELD || status == ERROR_INVALID_PARAMETER || status == ERROR_ACCESS_DENIED);
            return;
        }
    }
    Array<String> languages;
    languages.Push("en_US");
    const ToolResult result = CallTool(CreateI18nCheckTool(), CheckArguments(project, languages, true, 200, false).Data(),
                                       &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(!data.GetBoolean("scanComplete", true));
    CHECK_INTEGER(data.GetInteger("skippedDirectories"), 3);
    CHECK_INTEGER(data.GetInteger("scannedFiles"), 0);
    CHECK_INTEGER(data.GetInteger("issueCount"), 0);
    CHECK(!data.Serialize().Contains("Private text"));
    for (const char* path : paths) {
        CHECK(RemoveEmptyDirectory(JoinPath(project, path), error));
    }
}

TEST_CASE(I18nRejectsLinkedSourcesAndResources) {
    FakeDeveco fake("I18nLinkedFiles");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    const String other = JoinPath(fake.ScratchDirectory(), "Outside.ets");
    REQUIRE(WriteProjectFile(other, "Text('Private text')"));
    const char* paths[] = {"entry\\src\\main\\ets\\Index.ets", "AppScope\\resources\\base\\element\\private.json"};
    for (const char* path : paths) {
        uint32_t error = 0;
        const String file = JoinPath(project, path);
        REQUIRE(CreateDirectories(ParentOf(file), error));
        REQUIRE(CreateHardLinkW(WideString(file).Data(), WideString(other).Data(), nullptr));
    }
    Array<String> languages;
    languages.Push("en_US");
    const ToolResult result = CallTool(CreateI18nCheckTool(), CheckArguments(project, languages, true, 200, false).Data(),
                                       &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(!data.GetBoolean("scanComplete", true));
    CHECK_INTEGER(data.GetInteger("scannedFiles"), 0);
    CHECK_INTEGER(data.GetInteger("skippedFiles"), 2);
    CHECK_INTEGER(data.GetInteger("readErrors"), 2);
    CHECK(!data.Serialize().Contains("Private text"));
}

TEST_CASE(I18nIncompleteSourceScan) {
    FakeDeveco fake("I18nIncompleteSourceScan");
    REQUIRE(fake.IsReady());
    String project;
    REQUIRE(PrepareTranslationProject(fake, "Incomplete", project));
    REQUIRE(WriteProjectFile(JoinPath(project, "entry/src/main/ets/pages/Invalid.ets"), String("\xff")));
    Array<String> languages;
    languages.Push("zh_CN");
    const String args = CheckArguments(project, languages, true, 200, false);
    const ToolResult result = CallTool(CreateI18nCheckTool(), args.Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(!data.GetBoolean("scanComplete", true));
    CHECK_INTEGER(data.GetInteger("skippedFiles"), 1);
    CHECK_INTEGER(data.GetInteger("readErrors"), 1);
    CHECK(!data.GetBoolean("truncated"));
}

TEST_CASE(I18nCheck) {
    FakeDeveco fake("I18nCheck");
    REQUIRE(fake.IsReady());
    String project;
    REQUIRE(PrepareTranslationProject(fake, "App", project));
    Array<String> languages;
    languages.Push(String("zh_CN"));
    languages.Push(String("ar"));
    const ToolResult result = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, true, 200, false).Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* foundLanguages = data.Find(String("languages"));
    REQUIRE(foundLanguages != nullptr);
    REQUIRE(foundLanguages->Count() == 1);
    CHECK_TEXT(foundLanguages->ItemAt(0).AsText().Data(), "zh_CN");
    const JsonValue issues = data.Find(String("issues")) != nullptr ? *data.Find(String("issues")) : JsonValue();
    REQUIRE(issues.Count() > 0);

    const JsonValue* missing = FindIssueOfKind(issues, "entry", "missingTranslation");
    REQUIRE(missing != nullptr);
    CHECK_TEXT(missing->GetText(String("key")).Data(), "bye");

    const JsonValue* extra = FindIssueOfKind(issues, "entry", "missingInBase");
    REQUIRE(extra != nullptr);
    CHECK_TEXT(extra->GetText(String("key")).Data(), "extra");

    const JsonValue* mismatch = FindIssueOfKind(issues, "entry", "placeholderMismatch");
    REQUIRE(mismatch != nullptr);
    CHECK_TEXT(mismatch->GetText(String("key")).Data(), "hello");
    CHECK_TEXT(mismatch->GetText(String("detail")).Data(), "base: %s; zh_CN: none");

    const JsonValue* missingLanguage = FindIssueOfKind(issues, "entry", "missingLanguage");
    REQUIRE(missingLanguage != nullptr);
    CHECK_TEXT(missingLanguage->GetText(String("language")).Data(), "ar");

    const JsonValue* hardcoded = FindIssueOfKind(issues, "entry", "hardcodedText");
    REQUIRE(hardcoded != nullptr);
    CHECK_INTEGER(hardcoded->GetInteger(String("line")), 1);
}

TEST_CASE(I18nCheckLimit) {
    FakeDeveco fake("I18nCheckLimit");
    REQUIRE(fake.IsReady());
    String project;
    REQUIRE(PrepareTranslationProject(fake, "App", project));
    Array<String> languages;
    languages.Push(String("zh_CN"));
    languages.Push(String("ar"));

    const ToolResult limited = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, true, 1, true).Data(), &fake.Settings(), nullptr);
    REQUIRE(!limited.IsError());
    const JsonValue limitedData = DataOf(limited);
    const JsonValue limitedIssues = limitedData.Find(String("issues")) != nullptr ? *limitedData.Find(String("issues"))
                                                                                  : JsonValue();
    CHECK_INTEGER(limitedIssues.Count(), 1);
    CHECK(limitedData.GetBoolean(String("truncated"), false));

    const ToolResult noSources = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, false, 200, false).Data(), &fake.Settings(), nullptr);
    REQUIRE(!noSources.IsError());
    const JsonValue noSourcesData = DataOf(noSources);
    const JsonValue counts = noSourcesData.Find(String("counts")) != nullptr ? *noSourcesData.Find(String("counts"))
                                                                             : JsonValue();
    CHECK(counts.IsObject());
    CHECK(counts.Find(String("hardcodedText")) == nullptr);
}

TEST_CASE(I18nCheckLanguage) {
    FakeDeveco fake("I18nCheckLanguage");
    REQUIRE(fake.IsReady());
    String project;
    REQUIRE(PrepareTranslationProject(fake, "App", project));
    Array<String> languages;
    languages.Push(String("base"));
    const ToolResult result = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, true, 200, false).Data(), &fake.Settings(), nullptr);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The language is not valid: base");
    languages[0] = "";
    const ToolResult empty = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, true, 200, false).Data(), &fake.Settings(), nullptr);
    CHECK(empty.IsError());
}

TEST_CASE(I18nCheckSplitResourceFiles) {
    FakeDeveco fake("I18nCheckSplitResourceFiles");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    const String res = JoinPath(project, "entry/src/main/resources");
    REQUIRE(WriteProjectFile(JoinPath(res, "base/element/board_strings.json"),
        R"json({"string":[{"name":"board","value":"%s: %d"}]})json"));
    REQUIRE(WriteProjectFile(JoinPath(res, "base/element/stats_strings.json"),
        R"json({"string":[{"name":"stats","value":"%1$s: %2$d"}]})json"));
    REQUIRE(WriteProjectFile(JoinPath(res, "en_US/element/labels.json"),
        R"json({"string":[{"name":"stats","value":"%2$d by %1$s"}]})json"));
    REQUIRE(WriteProjectFile(JoinPath(res, "en_US/element/other.json"),
        R"json({"string":[{"name":"board","value":"%d by %s"}]})json"));
    Array<String> languages;
    languages.Push("en_US");
    const ToolResult result = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, false, 200, false).Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK(data.GetBoolean("scanComplete"));
    CHECK_INTEGER(data.GetInteger("scannedFiles"), 4);
    CHECK_INTEGER(data.GetInteger("issueCount"), 1);
    const JsonValue* issues = data.Find("issues");
    REQUIRE(issues != nullptr);
    const JsonValue* mismatch = FindIssueOfKind(*issues, "entry", "placeholderMismatch");
    REQUIRE(mismatch != nullptr);
    CHECK_TEXT(mismatch->GetText("key").Data(), "board");
    CHECK_TEXT(mismatch->GetText("detail").Data(), "base: %s %d; en_US: %d %s");
}

TEST_CASE(I18nRejectsMalformedKnownResources) {
    FakeDeveco fake("I18nRejectsMalformedKnownResources");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "Types");
    REQUIRE(!project.IsEmpty());
    const String path = JoinPath(project, "entry/src/main/resources/base/element/invalid.json");
    Array<String> languages;
    languages.Push("en_US");
    const String args = CheckArguments(project, languages, false, 200, false);
    const char* invalid[] = {
        "[]", R"({"string":{}})", R"({"string":[null]})", R"({"string":[{"value":"name missing"}]})",
        R"({"string":[{"name":"t","value":false}]})", R"({"plural":[{"name":"t","value":[{"value":"one"}]}]})",
        R"({"strarray":[{"name":"t","value":["One",null]}]})"
    };
    for (const auto* content : invalid) {
        REQUIRE(WriteProjectFile(path, content));
        const JsonValue data = DataOf(CallTool(CreateI18nCheckTool(), args.Data(), &fake.Settings(), nullptr));
        CHECK(!data.GetBoolean("scanComplete", true));
        REQUIRE(data.Find("issues") != nullptr);
        CHECK(HasIssueOfKind(*data.Find("issues"), "entry", "invalidFile"));
    }
}

TEST_CASE(I18nReportsTranslationsWithoutBase) {
    FakeDeveco fake("I18nReportsTranslationsWithoutBase");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "NoBase");
    REQUIRE(!project.IsEmpty());
    Array<String> languages;
    languages.Push("en_US");
    const String args = CheckArguments(project, languages, false, 200, false);
    const JsonValue empty = DataOf(CallTool(CreateI18nCheckTool(), args.Data(), &fake.Settings(), nullptr));
    CHECK(empty.GetBoolean("scanComplete"));
    REQUIRE(WriteProjectFile(JoinPath(project, "entry/src/main/resources/en_US/element/strings.json"),
        R"({"string":[{"name":"welcome","value":"Hi"}]})"));
    const JsonValue data = DataOf(CallTool(CreateI18nCheckTool(), args.Data(), &fake.Settings(), nullptr));
    CHECK(!data.GetBoolean("scanComplete", true));
    REQUIRE(data.Find("issues") != nullptr);
    CHECK(HasIssueOfKind(*data.Find("issues"), "entry", "missingBase"));
    CHECK(HasIssueOfKind(*data.Find("issues"), "entry", "missingInBase"));
}

TEST_CASE(I18nCheckMissingLanguageWithoutSimpleStrings) {
    FakeDeveco fake("I18nCheckMissingLanguageWithoutSimpleStrings");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    REQUIRE(WriteProjectFile(JoinPath(project, "entry/src/main/resources/base/element/tabs.json"),
        R"json({"strarray":[{"name":"tabs","value":["Board","Stats"]}]})json"));
    REQUIRE(WriteProjectFile(JoinPath(project, "AppScope/resources/base/element/items.json"),
        R"json({"plural":[{"name":"items","value":[{"quantity":"other","value":"Items"}]}]})json"));
    Array<String> languages;
    languages.Push("en_US");
    const ToolResult result = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, false, 200, false).Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* issues = data.Find("issues");
    REQUIRE(issues != nullptr);
    CHECK(HasIssueOfKind(*issues, "entry", "missingLanguage"));
    CHECK(HasIssueOfKind(*issues, "AppScope", "missingLanguage"));
}

TEST_CASE(I18nCheckMixedArkTsCalls) {
    FakeDeveco fake("I18nCheckMixedArkTsCalls");
    REQUIRE(fake.IsReady());
    const String project = CreateSampleProject(fake, "App");
    REQUIRE(!project.IsEmpty());
    REQUIRE(WriteProjectFile(JoinPath(project, "entry/src/main/ets/pages/Index.ets"),
        "Text($r('app.string.title')); Button('Save')\n"
        "console.info(\n  wrap('\xE4\xB8\xAD'), '\xE4\xB8\xAD'); Text(/* hint */ 'Next')\n"
        "const label = $r('app.string.title') || '\xE4\xB8\xAD'\n"
        "import { Label } from './\xE4\xB8\xAD'\n"
        "sampleText('core_sample_title_1'); loadButton('config'); _Span('key'); $Text('value')\n"
        "row.accessibilityText('Label')\n"));
    Array<String> languages;
    languages.Push("en_US");
    const ToolResult result = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, true, 200, false).Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue* issues = data.Find("issues");
    REQUIRE(issues != nullptr);
    REQUIRE(issues->Count() == 4);
    CHECK_TEXT(issues->ItemAt(0).GetText("detail").Data(), "Save");
    CHECK_TEXT(issues->ItemAt(1).GetText("detail").Data(), "Next");
    CHECK_INTEGER(issues->ItemAt(2).GetInteger("line"), 4);
    CHECK_TEXT(issues->ItemAt(3).GetText("detail").Data(), "Label");
}

TEST_CASE(I18nCheckRegions) {
    FakeDeveco fake("I18nCheckRegions");
    REQUIRE(fake.IsReady());
    String project;
    REQUIRE(PrepareTranslationProject(fake, "App", project));
    const String extraFile = JoinPath(project, String("AppScope\\resources\\base\\element\\extra.json"));
    REQUIRE(WriteProjectFile(extraFile, String("{\"string\":[{\"name\":\"extra_name\",\"value\":\"Name\"}]}")));
    Array<String> languages;
    languages.Push(String("zh"));
    const ToolResult result = CallTool(
        CreateI18nCheckTool(), CheckArguments(project, languages, true, 200, false).Data(), &fake.Settings(), nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    const JsonValue issues = data.Find(String("issues")) != nullptr ? *data.Find(String("issues")) : JsonValue();
    CHECK(!HasIssueOfKind(issues, "entry", "missingLanguage"));
    const JsonValue* missingLanguage = FindIssueOfKind(issues, "AppScope", "missingLanguage");
    REQUIRE(missingLanguage != nullptr);
    CHECK_TEXT(missingLanguage->GetText(String("language")).Data(), "zh");
}

}  // namespace HarmonyMcp
