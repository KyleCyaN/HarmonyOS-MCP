#pragma once

#include "Adapters/ProjectModel.h"
#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct TranslationIssue {
    String kind;                        // "missingTranslation", "missingInBase", "placeholderMismatch", "missingLanguage", "invalidFile", "unavailableModule", "hardcodedText", "fixedSide"
    String module;                      // module name, "AppScope" for the app itself
    String language;                    // qualifier of the directory, may be empty
    String key;                         // name of the resource, may be empty
    String file;                        // absolute path, may be empty
    int64_t line = 0;                   // 0: unknown
    String detail;
};

struct TranslationScan {
    int64_t scannedFiles = 0;
    int64_t skippedFiles = 0;
    int64_t readErrors = 0;
    int64_t skippedDirectories = 0;
    bool limitReached = false;
};

struct SourceFinding {
    int64_t line = 0;
    String text;
};

// "zh_CN", "ar", "en_US-dark", "mcc460-zh_CN" -> language "zh_CN", "ar", "en_US", "zh_CN"; "base", "dark", "rawfile" -> empty.
String LanguageOf(const String& directoryName);
Array<String> FindPlaceholders(const String& text);         // "%d" in order, "%1$s" sorted by token, "%%" skipped
Array<SourceFinding> FindHardcodedTexts(const String& source);   // texts for the user that are written into ArkTS code
Array<SourceFinding> FindFixedSides(const String& source);       // left/right in margin, padding and position
// languages: languages that must exist, may be empty. languagesFound receives every language of the project once, sorted.
Array<TranslationIssue> CheckTranslations(const ProjectModel& project, const Array<String>& languages, bool checkSources, Array<String>& languagesFound, TranslationScan& scan);

}  // namespace HarmonyMcp
