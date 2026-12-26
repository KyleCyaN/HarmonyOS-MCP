#include "Adapters/TranslationCheck.h"

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Json5.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Core/WideString.h"

#include <string.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr size_t resourceFileLimitBytes = 4194304;
constexpr size_t sourceFileLimitBytes = 2097152;
constexpr size_t sourceFileLimit = 5000;
constexpr size_t detailLimitBytes = 100;
constexpr size_t sideSearchLimit = 2000;
const char* const languageWords[] = {"car", "tv", "sdpi", "mdpi", "ldpi", "dark"};
const char* const textContexts[] = {
    "Text(", "Button(", "Span(", ".title(", "placeholder:", "message:", "Radio(", ".accessibilityText("};

struct TextLiteral {
    int64_t line = 0;
    size_t start = 0;                   // index of the opening quote
    size_t end = 0;                     // index behind the closing quote
    String text;
    bool isTemplate = false;
    bool resourceArgument = false;
};

struct ResourceEntry {
    String key;
    String kind;
    String value;
    String file;
};

struct LanguageGroup {
    String language;
    Array<ResourceEntry> entries;
};

struct ResourceDirectory {
    String directory;
    String language;
};

struct PlaceCheck {
    String module;
    Array<ResourceEntry> baseEntries;
    Array<LanguageGroup> groups;
    bool hasBase = false;
};

bool IsAsciiLetter(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

bool IsAsciiDigit(char character) {
    return character >= '0' && character <= '9';
}

bool IsLetterOrDigit(char character) {
    return IsAsciiLetter(character) || IsAsciiDigit(character);
}

bool HasNonAsciiByte(const String& text) {
    for (size_t i = 0; i < text.Length(); ++i) {
        if (static_cast<unsigned char>(text[i]) >= 0x80) {
            return true;
        }
    }
    return false;
}

bool HasLetter(const String& text) {
    for (size_t i = 0; i < text.Length(); ++i) {
        if (IsAsciiLetter(text[i]) || static_cast<unsigned char>(text[i]) >= 0x80) {
            return true;
        }
    }
    return false;
}

bool MatchesAt(const String& text, size_t position, const char* word) {
    const size_t wordLength = strlen(word);
    return position + wordLength <= text.Length() && memcmp(text.Data() + position, word, wordLength) == 0;
}

bool IsLowerAscii(const String& text) {
    if (text.IsEmpty()) {
        return false;
    }
    for (size_t i = 0; i < text.Length(); ++i) {
        if (text[i] < 'a' || text[i] > 'z') {
            return false;
        }
    }
    return true;
}

bool IsUpperAscii(const String& text) {
    if (text.IsEmpty()) {
        return false;
    }
    for (size_t i = 0; i < text.Length(); ++i) {
        if (text[i] < 'A' || text[i] > 'Z') {
            return false;
        }
    }
    return true;
}

bool IsDigits(const String& text) {
    if (text.IsEmpty()) {
        return false;
    }
    for (size_t i = 0; i < text.Length(); ++i) {
        if (!IsAsciiDigit(text[i])) {
            return false;
        }
    }
    return true;
}

bool IsLanguageWord(const String& text) {
    for (size_t i = 0; i < sizeof(languageWords) / sizeof(languageWords[0]); ++i) {
        if (text == String(languageWords[i])) {
            return true;
        }
    }
    return false;
}

bool IsLanguageName(const String& text) {
    const Array<String> pieces = text.Split('_');
    if (pieces.IsEmpty() || pieces.Count() > 3) {
        return false;
    }
    if ((pieces[0].Length() != 2 && pieces[0].Length() != 3) || !IsLowerAscii(pieces[0])) {
        return false;
    }
    size_t next = 1;
    if (next < pieces.Count() && pieces[next].Length() == 4) {
        for (size_t i = 0; i < 4; ++i) {
            if (!IsAsciiLetter(pieces[next][i])) {
                return false;
            }
        }
        ++next;
    }
    if (next < pieces.Count()) {
        const String& region = pieces[next];
        if (!(region.Length() == 2 && IsUpperAscii(region)) && !(region.Length() == 3 && IsDigits(region))) {
            return false;
        }
        ++next;
    }
    return next == pieces.Count();
}

String CutUtf8(const String& text, size_t maximumBytes) {
    if (text.Length() <= maximumBytes) {
        return text;
    }
    size_t end = maximumBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    if (end == 0) {
        end = maximumBytes;
    }
    return text.Substring(0, end);
}

void AddSorted(Array<String>& texts, const String& text) {
    size_t position = texts.Count();
    for (size_t i = 0; i < texts.Count(); ++i) {
        if (strcmp(texts[i].Data(), text.Data()) > 0) {
            position = i;
            break;
        }
    }
    texts.Push(String());
    for (size_t j = texts.Count() - 1; j > position; --j) {
        texts[j] = Move(texts[j - 1]);
    }
    texts[position] = text;
}

bool ValueTexts(const JsonValue& container, bool plural, Array<String>& texts) {
    for (size_t i = 0; i < container.Count(); ++i) {
        const JsonValue& item = container.ItemAt(i);
        if (!plural && item.IsText()) {
            texts.Push(item.AsText());
        } else if (item.IsObject()) {
            const JsonValue* text = item.Find(String("value"));
            if (!text || !text->IsText() || (plural && item.GetText("quantity").Trim().IsEmpty())) {
                return false;
            }
            texts.Push(text->AsText());
        } else {
            return false;
        }
    }
    return !plural || !texts.IsEmpty();
}

bool ReadResourceArray(const JsonValue& array, const String& kind, const String& file, Array<ResourceEntry>& entries) {
    if (!array.IsArray()) {
        return false;
    }
    for (size_t i = 0; i < array.Count(); ++i) {
        const JsonValue& item = array.ItemAt(i);
        if (!item.IsObject()) {
            return false;
        }
        const JsonValue* keyValue = item.Find(String("name"));
        if (keyValue == nullptr || !keyValue->IsText() || keyValue->AsText().Trim().IsEmpty()) {
            return false;
        }
        ResourceEntry entry;
        entry.key = keyValue->AsText();
        entry.kind = kind;
        entry.file = file;
        const JsonValue* value = item.Find(String("value"));
        if (kind == "string" && value != nullptr && value->IsText()) {
            entry.value = value->AsText();
        } else if (kind != "string" && value != nullptr && value->IsArray()) {
            Array<String> texts;
            if (!ValueTexts(*value, kind == "plural", texts)) {
                return false;
            }
            for (size_t j = 0; j < texts.Count(); ++j) {
                if (j > 0) {
                    entry.value.AppendCharacter('\n');
                }
                entry.value.Append(texts[j]);
            }
        } else {
            return false;
        }
        entries.Push(Move(entry));
    }
    return true;
}

// The project root was resolved by OpenProject. Inspect each child before
// descending, including fixed names that do not come from a directory listing.
bool ScanDirectory(const String& path, bool optional, TranslationScan& scan, Array<DirectoryEntry>* entries = nullptr) {
    const WideString native(ExtendedPath(path));
    const DWORD attributes = GetFileAttributesW(native.Data());
    if (attributes == INVALID_FILE_ATTRIBUTES && optional && GetLastError() == ERROR_FILE_NOT_FOUND) {
        return false;
    }
    uint32_t error = 0;
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 || !SamePath(ResolveRealPath(path), path) ||
        (entries != nullptr && !ListDirectory(path, *entries, error))) {
        ++scan.skippedDirectories;
        ++scan.readErrors;
        return false;
    }
    return true;
}

// A queued file or one of its parent directories can change after enumeration.
// Verify the handle that supplies the bytes and reject alternate hard links.
bool ReadScanFile(const String& path, size_t limit, String& content, uint32_t& error) {
    const WideString native(ExtendedPath(path));
    const HANDLE file = CreateFileW(native.Data(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return false;
    }
    const WideString expected(path.StartsWith("\\\\") ? String("\\\\?\\UNC\\") + path.Substring(2) : String("\\\\?\\") + path);
    Array<wchar_t> actual;
    actual.Reserve(expected.Length() + 1);
    const DWORD length = GetFinalPathNameByHandleW(file, actual.Data(), static_cast<DWORD>(expected.Length() + 1),
                                                  FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    BY_HANDLE_FILE_INFORMATION info = {};
    error = 0;
    if (length == 0 || length != expected.Length() ||
        CompareStringOrdinal(actual.Data(), -1, expected.Data(), -1, TRUE) != CSTR_EQUAL ||
        !GetFileInformationByHandle(file, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
        error = ERROR_ACCESS_DENIED;
    } else if (info.nFileSizeHigh != 0 || info.nFileSizeLow > limit) {
        error = ERROR_FILE_TOO_LARGE;
    } else if (info.nFileSizeLow != 0) {
        Array<char> buffer;
        buffer.Reserve(info.nFileSizeLow);
        DWORD received = 0;
        if (!ReadFile(file, buffer.Data(), info.nFileSizeLow, &received, nullptr)) {
            error = GetLastError();
        } else if (received != info.nFileSizeLow) {
            error = ERROR_HANDLE_EOF;
        } else {
            content = String(buffer.Data(), received);
        }
    }
    CloseHandle(file);
    return error == 0;
}

void LoadResourceDirectory(const String& resourcesDirectory, const String& language, const String& module,
    Array<ResourceEntry>& entries, Array<TranslationIssue>& issues, TranslationScan& scan) {
    const String elementDirectory = JoinPath(resourcesDirectory, String("element"));
    Array<DirectoryEntry> directoryEntries;
    if (!ScanDirectory(resourcesDirectory, false, scan) || !ScanDirectory(elementDirectory, true, scan, &directoryEntries)) {
        return;
    }
    for (size_t i = 0; i < directoryEntries.Count(); ++i) {
        const DirectoryEntry& directoryEntry = directoryEntries[i];
        if (directoryEntry.isLink) {
            ++scan.skippedFiles;
            continue;
        }
        if (directoryEntry.isDirectory) {
            continue;
        }
        if (ExtensionOf(directoryEntry.name) != String(".json")) {
            continue;
        }
        const String file = JoinPath(elementDirectory, directoryEntry.name);
        String content;
        uint32_t readError = 0;
        if (!ReadScanFile(file, resourceFileLimitBytes, content, readError)) {
            ++scan.skippedFiles;
            ++scan.readErrors;
            scan.limitReached = scan.limitReached || readError == ERROR_FILE_TOO_LARGE;
            TranslationIssue issue;
            issue.kind = String("invalidFile");
            issue.module = module;
            issue.language = language;
            issue.file = file;
            issue.detail = DescribeSystemError(readError);
            issues.Push(Move(issue));
            continue;
        }
        JsonValue root;
        JsonParseError parseError;
        if (!ParseJson5(content, root, parseError)) {
            ++scan.skippedFiles;
            TranslationIssue issue;
            issue.kind = String("invalidFile");
            issue.module = module;
            issue.language = language;
            issue.file = file;
            issue.detail = parseError.message;
            issues.Push(Move(issue));
            continue;
        }
        // Commit only complete files. Never use a partial translation as evidence of coverage.
        Array<ResourceEntry> parsed;
        bool valid = root.IsObject();
        for (size_t j = 0; valid && j < root.Count(); ++j) {
            const JsonMember& member = root.MemberAt(j);
            const bool known = member.name == String("string") || member.name == String("plural") ||
                member.name == String("strarray");
            if (known) {
                valid = ReadResourceArray(member.value, member.name, file, parsed);
            }
        }
        if (!valid) {
            ++scan.skippedFiles;
            TranslationIssue issue;
            issue.kind = "invalidFile";
            issue.module = module;
            issue.language = language;
            issue.file = file;
            issue.detail = "Expected a resource object with valid named string, plural or strarray entries.";
            issues.Push(Move(issue));
            continue;
        }
        ++scan.scannedFiles;
        for (auto& entry : parsed) {
            entries.Push(Move(entry));
        }
    }
}

const ResourceEntry* FindEntry(const Array<ResourceEntry>& entries, const String& kind, const String& key) {
    for (size_t i = 0; i < entries.Count(); ++i) {
        if (entries[i].kind == kind && entries[i].key == key) {
            return &entries[i];
        }
    }
    return nullptr;
}

PlaceCheck LoadPlace(const String& module, const String& resourcesDirectory, Array<TranslationIssue>& issues, TranslationScan& scan) {
    PlaceCheck place;
    place.module = module;
    Array<DirectoryEntry> entries;
    if (!ScanDirectory(resourcesDirectory, true, scan, &entries)) {
        return place;
    }
    Array<ResourceDirectory> directories;
    for (size_t i = 0; i < entries.Count(); ++i) {
        const DirectoryEntry& entry = entries[i];
        if (entry.isLink && entry.isDirectory) {
            ++scan.skippedDirectories;
        }
        if (entry.isLink || !entry.isDirectory) {
            continue;
        }
        const String directory = JoinPath(resourcesDirectory, entry.name);
        if (entry.name == String("base")) {
            place.hasBase = true;
            LoadResourceDirectory(directory, String(), module, place.baseEntries, issues, scan);
            continue;
        }
        const String language = LanguageOf(entry.name);
        if (language.IsEmpty()) {
            continue;
        }
        ResourceDirectory resourceDirectory;
        resourceDirectory.directory = directory;
        resourceDirectory.language = language;
        directories.Push(Move(resourceDirectory));
    }
    for (size_t i = 0; i < directories.Count(); ++i) {
        const String& language = directories[i].language;
        size_t groupIndex = 0;
        while (groupIndex < place.groups.Count() && place.groups[groupIndex].language != language) {
            ++groupIndex;
        }
        if (groupIndex == place.groups.Count()) {
            LanguageGroup group;
            group.language = language;
            place.groups.Push(Move(group));
        }
        Array<ResourceEntry> loaded;
        LoadResourceDirectory(directories[i].directory, language, module, loaded, issues, scan);
        Array<ResourceEntry>& groupEntries = place.groups[groupIndex].entries;
        for (size_t j = 0; j < loaded.Count(); ++j) {
            if (FindEntry(groupEntries, loaded[j].kind, loaded[j].key) == nullptr) {
                groupEntries.Push(Move(loaded[j]));
            }
        }
    }
    return place;
}

bool LanguageFits(const String& wanted, const String& available) {
    if (wanted == available) {
        return true;
    }
    const bool wantedHasUnderscore = wanted.IndexOf(String("_")) != String::notFound;
    const bool availableHasUnderscore = available.IndexOf(String("_")) != String::notFound;
    if (wantedHasUnderscore == availableHasUnderscore) {
        return false;
    }
    const String& withoutUnderscore = wantedHasUnderscore ? available : wanted;
    const String& withUnderscore = wantedHasUnderscore ? wanted : available;
    return withoutUnderscore == withUnderscore.Substring(0, withUnderscore.IndexOf(String("_")));
}

String JoinPlaceholders(const Array<String>& placeholders) {
    if (placeholders.IsEmpty()) {
        return String("none");
    }
    String result;
    for (size_t i = 0; i < placeholders.Count(); ++i) {
        if (i > 0) {
            result.AppendCharacter(' ');
        }
        result.Append(placeholders[i]);
    }
    return result;
}

bool PlaceholdersEqual(const Array<String>& left, const Array<String>& right) {
    if (left.Count() != right.Count()) {
        return false;
    }
    for (size_t i = 0; i < left.Count(); ++i) {
        if (strcmp(left[i].Data(), right[i].Data()) != 0) {
            return false;
        }
    }
    return true;
}

void CheckPlace(const PlaceCheck& place, const Array<String>& languages, Array<TranslationIssue>& issues,
    Array<String>& languagesFound) {
    for (size_t i = 0; i < place.groups.Count(); ++i) {
        const String& language = place.groups[i].language;
        bool known = false;
        for (size_t j = 0; j < languagesFound.Count(); ++j) {
            if (languagesFound[j] == language) {
                known = true;
                break;
            }
        }
        if (!known) {
            AddSorted(languagesFound, language);
        }
    }
    if (!place.hasBase) {
        for (const auto& group : place.groups) {
            if (!group.entries.IsEmpty()) {
                TranslationIssue issue;
                issue.kind = "missingBase";
                issue.module = place.module;
                issue.file = group.entries[0].file;
                issue.detail = "Localized text has no base resource directory to compare against.";
                issues.Push(Move(issue));
                break;
            }
        }
    }
    if (place.hasBase || !place.groups.IsEmpty()) {
        for (size_t i = 0; i < place.groups.Count(); ++i) {
            const String& language = place.groups[i].language;
            const Array<ResourceEntry>& groupEntries = place.groups[i].entries;
            for (size_t j = 0; j < place.baseEntries.Count(); ++j) {
                const ResourceEntry& baseEntry = place.baseEntries[j];
                if (!HasLetter(baseEntry.value)) {
                    continue;
                }
                if (FindEntry(groupEntries, baseEntry.kind, baseEntry.key) != nullptr) {
                    continue;
                }
                TranslationIssue issue;
                issue.kind = String("missingTranslation");
                issue.module = place.module;
                issue.language = language;
                issue.key = baseEntry.key;
                issue.file = baseEntry.file;
                issue.detail = CutUtf8(baseEntry.value, detailLimitBytes);
                issues.Push(Move(issue));
            }
            for (size_t j = 0; j < groupEntries.Count(); ++j) {
                const ResourceEntry& entry = groupEntries[j];
                if (FindEntry(place.baseEntries, entry.kind, entry.key) != nullptr) {
                    continue;
                }
                TranslationIssue issue;
                issue.kind = String("missingInBase");
                issue.module = place.module;
                issue.language = language;
                issue.key = entry.key;
                issue.file = entry.file;
                issues.Push(Move(issue));
            }
            for (size_t j = 0; j < place.baseEntries.Count(); ++j) {
                const ResourceEntry& baseEntry = place.baseEntries[j];
                if (baseEntry.kind != String("string")) {
                    continue;
                }
                const ResourceEntry* found = FindEntry(groupEntries, baseEntry.kind, baseEntry.key);
                if (found == nullptr) {
                    continue;
                }
                const Array<String> basePlaceholders = FindPlaceholders(baseEntry.value);
                const Array<String> otherPlaceholders = FindPlaceholders(found->value);
                if (PlaceholdersEqual(basePlaceholders, otherPlaceholders)) {
                    continue;
                }
                TranslationIssue issue;
                issue.kind = String("placeholderMismatch");
                issue.module = place.module;
                issue.language = language;
                issue.key = baseEntry.key;
                issue.file = found->file;
                issue.detail = String("base: ") + JoinPlaceholders(basePlaceholders) + String("; ") + language +
                    String(": ") + JoinPlaceholders(otherPlaceholders);
                issues.Push(Move(issue));
            }
        }
        if (!place.baseEntries.IsEmpty()) {
            for (size_t i = 0; i < languages.Count(); ++i) {
                bool fits = false;
                for (size_t j = 0; j < place.groups.Count(); ++j) {
                    if (LanguageFits(languages[i], place.groups[j].language)) {
                        fits = true;
                        break;
                    }
                }
                if (fits) {
                    continue;
                }
                TranslationIssue issue;
                issue.kind = String("missingLanguage");
                issue.module = place.module;
                issue.language = languages[i];
                issues.Push(Move(issue));
            }
        }
    }
}

enum class CallKind { Ordinary, Ignored, ResourceKey, ResourceValue };

CallKind ClassifyCall(const String& source, size_t open) {
    size_t begin = open;
    while (begin > 0 && (source[begin - 1] == ' ' || source[begin - 1] == '\t' ||
                         source[begin - 1] == '\r' || source[begin - 1] == '\n')) {
        --begin;
    }
    const size_t end = begin;
    while (begin > 0) {
        const char previous = source[begin - 1];
        if (!IsLetterOrDigit(previous) && previous != '_' && previous != '$' && previous != '.') {
            break;
        }
        --begin;
    }
    const String name = source.Substring(begin, end - begin);
    if (name == "$r") {
        return CallKind::ResourceKey;
    }
    if (name == "$rawfile" || name.StartsWith("console.") || name.StartsWith("hilog.") ||
        (name == "Error" && begin >= 10 && MatchesAt(source, begin - 10, "throw new "))) {
        return CallKind::Ignored;
    }
    return CallKind::Ordinary;
}

void ScanArktText(const String& source, Array<TextLiteral>& literals, String& codeOnly) {
    const size_t length = source.Length();
    Array<char> codeBytes;
    codeBytes.Reserve(length + 1);
    for (size_t i = 0; i < length; ++i) {
        codeBytes.Push(source[i]);
    }
    codeBytes.Push('\0');
    char* modified = codeBytes.Data();

    enum class ScanState { Code, LineComment, BlockComment };
    ScanState state = ScanState::Code;
    int64_t line = 1;
    Array<CallKind> calls;
    bool inImport = false;
    for (size_t i = 0; i < length; ++i) {
        const char character = source[i];
        if (state == ScanState::Code) {
            if (character == '/' && i + 1 < length && source[i + 1] == '/') {
                modified[i] = ' ';
                modified[i + 1] = ' ';
                ++i;
                state = ScanState::LineComment;
            } else if (character == '/' && i + 1 < length && source[i + 1] == '*') {
                modified[i] = ' ';
                modified[i + 1] = ' ';
                ++i;
                state = ScanState::BlockComment;
            } else if (character == '(') {
                CallKind kind = ClassifyCall(source, i);
                if (!calls.IsEmpty() && calls.Last() == CallKind::Ignored) {
                    kind = CallKind::Ignored;
                } else if (!calls.IsEmpty() && calls.Last() == CallKind::ResourceValue && kind == CallKind::Ordinary) {
                    kind = CallKind::ResourceValue;
                }
                calls.Push(kind);
            } else if (character == ')' && !calls.IsEmpty()) {
                calls.RemoveAt(calls.Count() - 1);
            } else if (character == ',' && !calls.IsEmpty() && calls.Last() == CallKind::ResourceKey) {
                // Only the first argument of $r identifies the resource. Later arguments can be displayed verbatim.
                calls.Last() = CallKind::ResourceValue;
            } else if (character == 'i' && MatchesAt(source, i, "import ") &&
                (i == 0 || !IsLetterOrDigit(source[i - 1]))) {
                inImport = true;
            } else if (character == ';') {
                inImport = false;
            } else if (character == '\'' || character == '"' || character == '`') {
                TextLiteral literal;
                literal.line = line;
                literal.start = i;
                literal.isTemplate = character == '`';
                size_t j = i + 1;
                bool closed = false;
                while (j < length) {
                    const char inner = source[j];
                    if (inner == '\\' && j + 1 < length) {
                        if (source[j + 1] == '\n') {
                            ++line;
                        }
                        modified[j] = ' ';
                        modified[j + 1] = ' ';
                        j += 2;
                        continue;
                    }
                    if (inner == character) {
                        closed = true;
                        break;
                    }
                    if (inner == '\n') {
                        if (character != '`') {
                            // A single or double quoted text ends at the line end.
                            break;
                        }
                        ++line;
                    }
                    modified[j] = ' ';
                    ++j;
                }
                const bool atLineEnd = !closed && j < length && source[j] == '\n' && character != '`';
                literal.end = closed ? j + 1 : (atLineEnd ? j : length);
                literal.text = source.Substring(i + 1, j - i - 1);
                const CallKind kind = calls.IsEmpty() ? CallKind::Ordinary : calls.Last();
                if (kind != CallKind::Ignored && kind != CallKind::ResourceKey && !inImport) {
                    literal.resourceArgument = kind == CallKind::ResourceValue;
                    literals.Push(Move(literal));
                }
                if (closed) {
                    i = j;
                } else if (atLineEnd) {
                    i = j - 1;
                } else {
                    i = length;
                }
            } else if (character == '\n') {
                ++line;
                inImport = false;
            }
        } else if (state == ScanState::LineComment) {
            if (character == '\n') {
                ++line;
                inImport = false;
                state = ScanState::Code;
            } else {
                modified[i] = ' ';
            }
        } else {
            if (character == '*' && i + 1 < length && source[i + 1] == '/') {
                modified[i] = ' ';
                modified[i + 1] = ' ';
                ++i;
                state = ScanState::Code;
            } else if (character == '\n') {
                ++line;
            } else {
                modified[i] = ' ';
            }
        }
    }
    codeOnly = String(modified, length);
}

bool IsNonLatinCodePoint(uint32_t codePoint) {
    return (codePoint >= 0x3040 && codePoint <= 0x30FF) || (codePoint >= 0x3400 && codePoint <= 0x9FFF) ||
        (codePoint >= 0xAC00 && codePoint <= 0xD7AF) || (codePoint >= 0x0600 && codePoint <= 0x06FF) ||
        (codePoint >= 0x0400 && codePoint <= 0x04FF);
}

bool HasNonLatinCharacter(const String& text) {
    if (!HasNonAsciiByte(text)) {
        return false;
    }
    const size_t length = text.Length();
    size_t i = 0;
    while (i < length) {
        const unsigned char first = static_cast<unsigned char>(text[i]);
        if (first < 0x80) {
            ++i;
            continue;
        }
        size_t byteCount = 1;
        uint32_t codePoint = first;
        if ((first & 0xE0) == 0xC0) {
            byteCount = 2;
            codePoint = first & 0x1F;
        } else if ((first & 0xF0) == 0xE0) {
            byteCount = 3;
            codePoint = first & 0x0F;
        } else if ((first & 0xF8) == 0xF0) {
            byteCount = 4;
            codePoint = first & 0x07;
        }
        if (i + byteCount > length) {
            break;
        }
        for (size_t j = 1; j < byteCount; ++j) {
            codePoint = (codePoint << 6) | (static_cast<unsigned char>(text[i + j]) & 0x3F);
        }
        if (IsNonLatinCodePoint(codePoint)) {
            return true;
        }
        i += byteCount;
    }
    return false;
}

bool HasLetterOutsideExpressions(const String& text) {
    const size_t length = text.Length();
    size_t i = 0;
    while (i < length) {
        if (text[i] == '$' && i + 1 < length && text[i + 1] == '{') {
            int depth = 1;
            i += 2;
            while (i < length && depth > 0) {
                if (text[i] == '{') {
                    ++depth;
                } else if (text[i] == '}') {
                    --depth;
                }
                ++i;
            }
            continue;
        }
        if (IsAsciiLetter(text[i])) {
            return true;
        }
        ++i;
    }
    return false;
}

bool PrecededByTextContext(const String& source, const TextLiteral& literal) {
    const size_t start = literal.start;
    size_t position = start;
    while (position > 0) {
        const char previous = source[position - 1];
        if (previous == ' ' || previous == '\t' || previous == '\r' || previous == '\n') {
            --position;
            continue;
        }
        break;
    }
    for (size_t i = 0; i < sizeof(textContexts) / sizeof(textContexts[0]); ++i) {
        const char* context = textContexts[i];
        const size_t contextLength = strlen(context);
        if (position < contextLength || !MatchesAt(source, position - contextLength, context)) {
            continue;
        }
        // Text() is a component, but sampleText() can be a resource lookup helper.
        const size_t offset = position - contextLength;
        if (offset > 0 && context[0] != '.') {
            const char previous = source[offset - 1];
            if (IsLetterOrDigit(previous) || previous == '_' || previous == '$' || static_cast<unsigned char>(previous) >= 0x80) {
                continue;
            }
        }
        return true;
    }
    return false;
}

int64_t LineOfOffset(const String& source, size_t offset) {
    int64_t line = 1;
    for (size_t i = 0; i < offset && i < source.Length(); ++i) {
        if (source[i] == '\n') {
            ++line;
        }
    }
    return line;
}

void CollectHardcodedTexts(const String& source, Array<SourceFinding>& findings) {
    if (!IsValidUtf8(source)) {
        return;
    }
    Array<TextLiteral> literals;
    String codeOnly;
    ScanArktText(source, literals, codeOnly);
    for (size_t i = 0; i < literals.Count(); ++i) {
        const TextLiteral& literal = literals[i];
        bool isFinding = HasNonLatinCharacter(literal.text);
        if (!isFinding && HasLetter(literal.text) && (literal.resourceArgument || PrecededByTextContext(codeOnly, literal))) {
            isFinding = literal.isTemplate ? HasLetterOutsideExpressions(literal.text) : true;
        }
        if (!isFinding) {
            continue;
        }
        SourceFinding finding;
        finding.line = literal.line;
        finding.text = CutUtf8(literal.text, detailLimitBytes);
        findings.Push(Move(finding));
    }
}

void CollectFixedSides(const String& source, Array<SourceFinding>& findings) {
    Array<TextLiteral> literals;
    String codeOnly;
    ScanArktText(source, literals, codeOnly);
    const size_t codeLength = codeOnly.Length();
    for (size_t i = 0; i < codeLength; ++i) {
        if (codeOnly[i] != '.') {
            continue;
        }
        const char* callName = nullptr;
        if (MatchesAt(codeOnly, i, ".margin(")) {
            callName = "margin";
        } else if (MatchesAt(codeOnly, i, ".padding(")) {
            callName = "padding";
        } else if (MatchesAt(codeOnly, i, ".position(")) {
            callName = "position";
        }
        if (callName == nullptr) {
            continue;
        }
        const size_t bodyStart = i + 1 + strlen(callName) + 1;
        const size_t searchLimit = bodyStart + sideSearchLimit;
        const size_t searchEnd = searchLimit < codeLength ? searchLimit : codeLength;
        int depth = 1;
        size_t bodyEnd = searchEnd;
        for (size_t j = bodyStart; j < searchEnd; ++j) {
            const char character = codeOnly[j];
            if (character == '(') {
                ++depth;
            } else if (character == ')') {
                --depth;
                if (depth == 0) {
                    bodyEnd = j;
                    break;
                }
            }
        }
        bool foundLeft = false;
        bool foundRight = false;
        int64_t foundLine = 0;
        for (size_t j = bodyStart; j < bodyEnd; ++j) {
            const bool isLeft = MatchesAt(codeOnly, j, "left");
            const bool isRight = !isLeft && MatchesAt(codeOnly, j, "right");
            if (!isLeft && !isRight) {
                continue;
            }
            const size_t wordLength = isLeft ? 4 : 5;
            if (j > 0 && (IsLetterOrDigit(codeOnly[j - 1]) || codeOnly[j - 1] == '_' || codeOnly[j - 1] == '.')) {
                continue;
            }
            size_t after = j + wordLength;
            while (after < bodyEnd && (codeOnly[after] == ' ' || codeOnly[after] == '\t')) {
                ++after;
            }
            if (after >= bodyEnd || codeOnly[after] != ':') {
                continue;
            }
            if (foundLine == 0) {
                foundLine = LineOfOffset(source, j);
            }
            if (isLeft) {
                foundLeft = true;
            } else {
                foundRight = true;
            }
            j = after - 1;
        }
        if (!foundLeft && !foundRight) {
            continue;
        }
        SourceFinding finding;
        finding.line = foundLine;
        finding.text = String(callName);
        if (foundLeft) {
            finding.text.Append(String(" left"));
        }
        if (foundLeft && foundRight) {
            finding.text.Append(String(", right"));
        } else if (foundRight) {
            finding.text.Append(String(" right"));
        }
        findings.Push(Move(finding));
    }
}

void CollectSourceFindings(const String& file, const String& source, Array<TranslationIssue>& issues, const String& module) {
    Array<SourceFinding> textFindings;
    CollectHardcodedTexts(source, textFindings);
    for (size_t i = 0; i < textFindings.Count(); ++i) {
        TranslationIssue issue;
        issue.kind = String("hardcodedText");
        issue.module = module;
        issue.file = file;
        issue.line = textFindings[i].line;
        issue.detail = textFindings[i].text;
        issues.Push(Move(issue));
    }
    Array<SourceFinding> sideFindings;
    CollectFixedSides(source, sideFindings);
    for (size_t i = 0; i < sideFindings.Count(); ++i) {
        TranslationIssue issue;
        issue.kind = String("fixedSide");
        issue.module = module;
        issue.file = file;
        issue.line = sideFindings[i].line;
        issue.detail = sideFindings[i].text;
        issues.Push(Move(issue));
    }
}

void CollectEtsFiles(const String& directory, Array<String>& files, TranslationScan& scan) {
    Array<String> pending;
    pending.Push(directory);
    for (size_t index = 0; index < pending.Count(); ++index) {
        Array<DirectoryEntry> entries;
        if (!ScanDirectory(pending[index], index == 0, scan, &entries)) {
            continue;
        }
        for (size_t i = 0; i < entries.Count(); ++i) {
            const DirectoryEntry& entry = entries[i];
            if (entry.isLink) {
                if (entry.isDirectory) {
                    ++scan.skippedDirectories;
                } else if (ExtensionOf(entry.name) == ".ets") {
                    ++scan.skippedFiles;
                }
                continue;
            }
            const String path = JoinPath(pending[index], entry.name);
            if (entry.isDirectory) {
                pending.Push(path);
            } else if (ExtensionOf(entry.name) == ".ets") {
                if (files.Count() >= sourceFileLimit || entry.byteCount > sourceFileLimitBytes) {
                    ++scan.skippedFiles;
                    scan.limitReached = true;
                } else {
                    files.Push(path);
                }
            }
        }
    }
}

void CheckSourceDirectory(const String& etsDirectory, const String& module, Array<TranslationIssue>& issues, TranslationScan& scan) {
    Array<String> files;
    CollectEtsFiles(etsDirectory, files, scan);
    for (size_t i = 0; i < files.Count(); ++i) {
        String content;
        uint32_t readError = 0;
        if (!ReadScanFile(files[i], sourceFileLimitBytes, content, readError) || !IsValidUtf8(content)) {
            ++scan.readErrors;
            ++scan.skippedFiles;
            scan.limitReached = scan.limitReached || readError == ERROR_FILE_TOO_LARGE;
            continue;
        }
        ++scan.scannedFiles;
        CollectSourceFindings(files[i], content, issues, module);
    }
}

}  // namespace

String LanguageOf(const String& directoryName) {
    const Array<String> parts = directoryName.Split('-');
    for (size_t i = 0; i < parts.Count(); ++i) {
        if (!IsLanguageWord(parts[i]) && IsLanguageName(parts[i])) {
            return parts[i];
        }
    }
    return String();
}

Array<String> FindPlaceholders(const String& text) {
    Array<String> placeholders;
    Array<String> indexed;
    const size_t length = text.Length();
    size_t i = 0;
    while (i < length) {
        if (text[i] != '%') {
            ++i;
            continue;
        }
        if (i + 1 < length && text[i + 1] == '%') {
            i += 2;
            continue;
        }
        size_t index = i + 1;
        const size_t digitsStart = index;
        while (index < length && IsAsciiDigit(text[index])) {
            ++index;
        }
        const bool hasIndex = index > digitsStart;
        if (hasIndex) {
            if (index < length && text[index] == '$') {
                ++index;
            } else {
                index = i + 1;
            }
        }
        if (index >= length) {
            break;
        }
        size_t end = index;
        const char specifier = text[end];
        if (specifier == 'd' || specifier == 's') {
            ++end;
        } else if (specifier == 'f') {
            ++end;
        } else if (specifier == '.') {
            size_t digitsEnd = end + 1;
            while (digitsEnd < length && IsAsciiDigit(text[digitsEnd])) {
                ++digitsEnd;
            }
            if (digitsEnd == end + 1 || digitsEnd >= length || text[digitsEnd] != 'f') {
                ++i;
                continue;
            }
            end = digitsEnd + 1;
        } else {
            ++i;
            continue;
        }
        if (hasIndex) {
            AddSorted(indexed, text.Substring(i, end - i));
        } else {
            placeholders.Push(text.Substring(i, end - i));
        }
        i = end;
    }
    for (auto& item : indexed) {
        placeholders.Push(Move(item));
    }
    return placeholders;
}

Array<SourceFinding> FindHardcodedTexts(const String& source) {
    Array<SourceFinding> findings;
    CollectHardcodedTexts(source, findings);
    return findings;
}

Array<SourceFinding> FindFixedSides(const String& source) {
    Array<SourceFinding> findings;
    CollectFixedSides(source, findings);
    return findings;
}

Array<TranslationIssue> CheckTranslations(const ProjectModel& project, const Array<String>& languages, bool checkSources,
    Array<String>& languagesFound, TranslationScan& scan) {
    scan = TranslationScan();
    languagesFound.Clear();
    Array<TranslationIssue> issues;
    const String appScope = JoinPath(project.directory, "AppScope");
    if (ScanDirectory(appScope, true, scan)) {
        CheckPlace(LoadPlace("AppScope", JoinPath(appScope, "resources"), issues, scan), languages, issues, languagesFound);
    }
    for (const ProjectModule& module : project.modules) {
        Array<DirectoryEntry> entries;
        const bool inside = IsPathInside(module.path, project.directory);
        if (!inside || !ScanDirectory(module.path, false, scan, &entries)) {
            if (!inside) {
                ++scan.skippedDirectories;
                ++scan.readErrors;
            }
            TranslationIssue issue;
            issue.kind = "unavailableModule";
            issue.module = module.name;
            issue.file = module.path;
            issue.detail = "Cannot read the declared module directory.";
            issues.Push(Move(issue));
            continue;
        }
        const String src = JoinPath(module.path, "src");
        const String mainDirectory = JoinPath(src, "main");
        if (!ScanDirectory(src, true, scan) || !ScanDirectory(mainDirectory, true, scan)) {
            continue;
        }
        CheckPlace(LoadPlace(module.name, JoinPath(mainDirectory, "resources"), issues, scan), languages, issues, languagesFound);
        if (checkSources) {
            CheckSourceDirectory(JoinPath(mainDirectory, "ets"), module.name, issues, scan);
        }
    }
    return issues;
}

}  // namespace HarmonyMcp
