#include "TestFramework.h"
#include "FakeDeveco.h"
#include "ToolTestSupport.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Tools/TranslationTools.h"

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
