#include "Tools/TranslationTools.h"

#include "Adapters/TranslationCheck.h"
#include "Core/Json.h"
#include "Core/String.h"
#include "Tools/ProjectSupport.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const i18nCheckSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"project\":{\"type\":\"string\",\"description\":\"Absolute path of the project directory. Optional when exactly one "
    "project root is configured.\"},"
    "\"languages\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":50,\"items\":{\"type\":\"string\"},\"description\":\"Languages "
    "that must exist, for example [\\\"en_US\\\",\\\"ar\\\"].\"},"
    "\"checkSources\":{\"type\":\"boolean\",\"description\":\"Look into the ArkTS code too. Default true.\"},"
    "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":1000,\"description\":\"Largest number of issues in the answer. "
    "Default 200.\"}"
    "},\"additionalProperties\":false}";

constexpr int64_t defaultLimit = 200;

const char* const issueKindNames[] = {
    "missingTranslation", "missingInBase", "missingBase", "placeholderMismatch", "missingLanguage", "invalidFile", "unavailableModule", "hardcodedText", "fixedSide"};

JsonValue IssueToJson(const TranslationIssue& issue) {
    JsonValue item = JsonValue::NewObject();
    item.SetText("kind", issue.kind);
    item.SetText("module", issue.module);
    if (!issue.language.IsEmpty()) {
        item.SetText("language", issue.language);
    }
    if (!issue.key.IsEmpty()) {
        item.SetText("key", issue.key);
    }
    if (!issue.file.IsEmpty()) {
        item.SetText("file", issue.file);
    }
    if (issue.line != 0) {
        item.SetInteger("line", issue.line);
    }
    if (!issue.detail.IsEmpty()) {
        item.SetText("detail", issue.detail);
    }
    return item;
}

class I18nCheckTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "i18n_check",
            "Check the translations",
            "Compares the text resources of all languages of a project and finds missing translations, different placeholders, texts "
            "written into the code, and left/right distances that do not turn around in right-to-left languages.",
            i18nCheckSchemaText);
        description.readOnly = true;
        description.idempotent = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        ProjectModel project;
        String problem;
        if (!OpenProject(arguments, *context.configuration, false, project, problem)) {
            return ToolResult::Failure(problem);
        }
        Array<String> wantedLanguages;
        const JsonValue* languagesValue = arguments.Find(String("languages"));
        if (languagesValue != nullptr && languagesValue->IsArray()) {
            for (size_t i = 0; i < languagesValue->Count(); ++i) {
                const String text = languagesValue->ItemAt(i).AsText();
                if (text.IsEmpty() || LanguageOf(text) != text) {
                    return ToolResult::Failure(String("The language is not valid: ") + text);
                }
                wantedLanguages.Push(text);
            }
        }
        const bool checkSources = arguments.GetBoolean(String("checkSources"), true);
        const int64_t requestedLimit = arguments.GetInteger(String("limit"), defaultLimit);
        const size_t issueLimit = requestedLimit > 0 ? static_cast<size_t>(requestedLimit) : static_cast<size_t>(defaultLimit);

        Array<String> languagesFound;
        TranslationScan scan;
        const Array<TranslationIssue> issues = CheckTranslations(project, wantedLanguages, checkSources, languagesFound, scan);

        JsonValue data = JsonValue::NewObject();
        data.SetText("project", project.directory);
        bool complete = scan.skippedFiles == 0 && scan.skippedDirectories == 0 && scan.readErrors == 0;
        data.SetInteger("scannedFiles", scan.scannedFiles);
        data.SetInteger("skippedFiles", scan.skippedFiles);
        data.SetInteger("skippedDirectories", scan.skippedDirectories);
        data.SetInteger("readErrors", scan.readErrors);
        data.SetBoolean("limitReached", scan.limitReached);
        data.Set("languages", TextArrayToJson(languagesFound));
        data.SetInteger("issueCount", static_cast<int64_t>(issues.Count()));
        JsonValue counts = JsonValue::NewObject();
        for (size_t k = 0; k < sizeof(issueKindNames) / sizeof(issueKindNames[0]); ++k) {
            const String kindName(issueKindNames[k]);
            int64_t count = 0;
            for (size_t i = 0; i < issues.Count(); ++i) {
                if (issues[i].kind == kindName) {
                    ++count;
                }
            }
            if (count > 0) {
                if (kindName == "missingBase") {
                    complete = false;
                }
                counts.SetInteger(kindName, count);
            }
        }
        data.SetBoolean("scanComplete", complete);
        data.Set("counts", Move(counts));
        JsonValue issueList = JsonValue::NewArray();
        const size_t shownCount = issues.Count() < issueLimit ? issues.Count() : issueLimit;
        for (size_t i = 0; i < shownCount; ++i) {
            issueList.Push(IssueToJson(issues[i]));
        }
        data.Set("issues", Move(issueList));
        if (issues.Count() > issueLimit) {
            data.SetBoolean("truncated", true);
        }
        return ToolResult::SuccessWithData(data);
    }
};

}  // namespace

OwnedPointer<Tool> CreateI18nCheckTool() {
    return OwnedPointer<Tool>(new I18nCheckTool());
}

}  // namespace HarmonyMcp
