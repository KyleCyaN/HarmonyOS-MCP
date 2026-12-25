#include "String.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "Memory.h"

namespace HarmonyMcp {

namespace {

const char* const emptyText = "";

char ToLowerAscii(char character) {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<char>(character - 'A' + 'a');
    }
    return character;
}

bool IsTrimCharacter(char character) {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n'
        || character == '\v' || character == '\f';
}

}  // namespace

String::String(const char* text) {
    if (text != nullptr) {
        Append(text, strlen(text));
    }
}

String::String(const char* text, size_t byteCount) {
    if (text != nullptr && byteCount > 0) {
        ReserveForCount(byteCount);
        memcpy(characters, text, byteCount);
        characterCount = byteCount;
        characters[characterCount] = '\0';
    }
}

String::String(const String& other) {
    if (other.characterCount > 0) {
        ReserveForCount(other.characterCount);
        memcpy(characters, other.characters, other.characterCount);
        characterCount = other.characterCount;
        characters[characterCount] = '\0';
    }
}

String::String(String&& other) noexcept
    : characters(other.characters), characterCount(other.characterCount), characterCapacity(other.characterCapacity) {
    other.characters = nullptr;
    other.characterCount = 0;
    other.characterCapacity = 0;
}

String& String::operator=(const String& other) {
    if (this != &other) {
        String copy(other);
        Swap(*this, copy);
    }
    return *this;
}

String& String::operator=(String&& other) noexcept {
    if (this != &other) {
        FreeMemory(characters);
        characters = other.characters;
        characterCount = other.characterCount;
        characterCapacity = other.characterCapacity;
        other.characters = nullptr;
        other.characterCount = 0;
        other.characterCapacity = 0;
    }
    return *this;
}

String::~String() {
    FreeMemory(characters);
}

String String::Format(const char* format, ...) {
    if (format == nullptr) {
        return String();
    }
    va_list argumentList;
    va_start(argumentList, format);
    va_list countedList;
    va_copy(countedList, argumentList);
    int formattedLength = vsnprintf(nullptr, 0, format, countedList);
    va_end(countedList);
    if (formattedLength <= 0) {
        va_end(argumentList);
        return String();
    }
    String result;
    size_t byteCount = static_cast<size_t>(formattedLength);
    result.Reserve(byteCount);
    vsnprintf(result.characters, byteCount + 1, format, argumentList);
    va_end(argumentList);
    result.characterCount = byteCount;
    result.characters[byteCount] = '\0';
    return result;
}

String String::FromInteger(int64_t value) {
    return Format("%lld", static_cast<long long>(value));
}

const char* String::Data() const noexcept {
    return characters != nullptr ? characters : emptyText;
}

size_t String::Length() const noexcept {
    return characterCount;
}

bool String::IsEmpty() const noexcept {
    return characterCount == 0;
}

char String::operator[](size_t index) const noexcept {
    return Data()[index];
}

void String::Reserve(size_t minimumLength) {
    ReserveForCount(minimumLength);
}

void String::Clear() noexcept {
    characterCount = 0;
    if (characters != nullptr) {
        characters[0] = '\0';
    }
}

void String::Append(const String& text) {
    AppendBytes(text.characters, text.characterCount);
}

void String::Append(const char* text) {
    if (text != nullptr) {
        AppendBytes(text, strlen(text));
    }
}

void String::Append(const char* text, size_t byteCount) {
    AppendBytes(text, byteCount);
}

void String::AppendCharacter(char character) {
    ReserveForCount(characterCount + 1);
    characters[characterCount] = character;
    ++characterCount;
    characters[characterCount] = '\0';
}

bool String::Equals(const char* text, size_t byteCount) const noexcept {
    if (text == nullptr) {
        return characterCount == 0 && byteCount == 0;
    }
    if (characterCount != byteCount) {
        return false;
    }
    return byteCount == 0 || memcmp(Data(), text, byteCount) == 0;
}

bool String::EqualsIgnoreCase(const String& other) const noexcept {
    if (characterCount != other.characterCount) {
        return false;
    }
    const char* left = Data();
    const char* right = other.Data();
    for (size_t i = 0; i < characterCount; ++i) {
        if (ToLowerAscii(left[i]) != ToLowerAscii(right[i])) {
            return false;
        }
    }
    return true;
}

size_t String::IndexOf(const String& needle, size_t startIndex) const noexcept {
    if (startIndex > characterCount) {
        return notFound;
    }
    if (needle.characterCount == 0) {
        return startIndex;
    }
    if (needle.characterCount > characterCount - startIndex) {
        return notFound;
    }
    const char* haystack = Data();
    const char* searchText = needle.Data();
    size_t lastStart = characterCount - needle.characterCount;
    for (size_t i = startIndex; i <= lastStart; ++i) {
        if (memcmp(haystack + i, searchText, needle.characterCount) == 0) {
            return i;
        }
    }
    return notFound;
}

size_t String::LastIndexOf(char character) const noexcept {
    const char* text = Data();
    for (size_t i = characterCount; i > 0; --i) {
        if (text[i - 1] == character) {
            return i - 1;
        }
    }
    return notFound;
}

bool String::Contains(const String& needle) const noexcept {
    return IndexOf(needle) != notFound;
}

bool String::StartsWith(const String& prefix) const noexcept {
    if (prefix.characterCount > characterCount) {
        return false;
    }
    return prefix.characterCount == 0 || memcmp(Data(), prefix.Data(), prefix.characterCount) == 0;
}

bool String::EndsWith(const String& suffix) const noexcept {
    if (suffix.characterCount > characterCount) {
        return false;
    }
    if (suffix.characterCount == 0) {
        return true;
    }
    return memcmp(Data() + characterCount - suffix.characterCount, suffix.Data(), suffix.characterCount) == 0;
}

String String::Substring(size_t startIndex, size_t byteCount) const {
    if (startIndex >= characterCount) {
        return String();
    }
    size_t available = characterCount - startIndex;
    size_t takeCount = byteCount < available ? byteCount : available;
    return String(Data() + startIndex, takeCount);
}

String String::Trim() const {
    const char* text = Data();
    size_t startIndex = 0;
    while (startIndex < characterCount && IsTrimCharacter(text[startIndex])) {
        ++startIndex;
    }
    size_t endIndex = characterCount;
    while (endIndex > startIndex && IsTrimCharacter(text[endIndex - 1])) {
        --endIndex;
    }
    return String(text + startIndex, endIndex - startIndex);
}

String String::ToLower() const {
    String result;
    result.ReserveForCount(characterCount);
    const char* text = Data();
    for (size_t i = 0; i < characterCount; ++i) {
        result.characters[i] = ToLowerAscii(text[i]);
    }
    result.characterCount = characterCount;
    result.characters[characterCount] = '\0';
    return result;
}

String String::Replace(const String& needle, const String& replacement) const {
    if (needle.characterCount == 0) {
        return String(*this);
    }
    String result;
    size_t searchIndex = 0;
    for (;;) {
        size_t foundIndex = IndexOf(needle, searchIndex);
        if (foundIndex == notFound) {
            result.AppendBytes(Data() + searchIndex, characterCount - searchIndex);
            break;
        }
        result.AppendBytes(Data() + searchIndex, foundIndex - searchIndex);
        result.AppendBytes(replacement.characters, replacement.characterCount);
        searchIndex = foundIndex + needle.characterCount;
    }
    return result;
}

Array<String> String::Split(char separator) const {
    Array<String> parts;
    const char* text = Data();
    size_t segmentStart = 0;
    for (size_t i = 0; i < characterCount; ++i) {
        if (text[i] == separator) {
            parts.Push(String(text + segmentStart, i - segmentStart));
            segmentStart = i + 1;
        }
    }
    parts.Push(String(text + segmentStart, characterCount - segmentStart));
    return parts;
}

Array<String> String::SplitLines() const {
    Array<String> lines;
    if (characterCount == 0) {
        return lines;
    }
    const char* text = Data();
    size_t lineStart = 0;
    for (size_t i = 0; i <= characterCount; ++i) {
        bool isLineEnd = i == characterCount;
        bool isBreak = !isLineEnd && text[i] == '\n';
        if (isLineEnd && lineStart == characterCount) {
            break;
        }
        if (!isLineEnd && !isBreak) {
            continue;
        }
        size_t lineEnd = i;
        if (lineEnd > lineStart && text[lineEnd - 1] == '\r') {
            --lineEnd;
        }
        lines.Push(String(text + lineStart, lineEnd - lineStart));
        lineStart = i + 1;
    }
    return lines;
}

bool String::ParseInteger(int64_t& value) const noexcept {
    if (characterCount == 0) {
        return false;
    }
    const char* text = Data();
    size_t index = 0;
    bool isNegative = false;
    if (text[0] == '-') {
        isNegative = true;
        index = 1;
    }
    if (index == characterCount) {
        return false;
    }
    const uint64_t limit = isNegative ? static_cast<uint64_t>(INT64_MAX) + 1 : static_cast<uint64_t>(INT64_MAX);
    const uint64_t radix = 10;
    uint64_t accumulator = 0;
    for (; index < characterCount; ++index) {
        char digitCharacter = text[index];
        if (digitCharacter < '0' || digitCharacter > '9') {
            return false;
        }
        uint64_t digit = static_cast<uint64_t>(digitCharacter - '0');
        if (accumulator > (limit - digit) / radix) {
            return false;
        }
        accumulator = accumulator * radix + digit;
    }
    if (isNegative) {
        value = accumulator == static_cast<uint64_t>(INT64_MAX) + 1
            ? INT64_MIN
            : -static_cast<int64_t>(accumulator);
    } else {
        value = static_cast<int64_t>(accumulator);
    }
    return true;
}

void String::ReserveForCount(size_t minimumLength) {
    // Keep the buffer large enough for the current contents even when asked for less.
    size_t neededLength = minimumLength > characterCount ? minimumLength : characterCount;
    if (characters != nullptr && characterCapacity >= neededLength) {
        return;
    }
    size_t newCapacity = characterCapacity == 0 ? 15 : characterCapacity * 2;
    if (newCapacity < neededLength) {
        newCapacity = neededLength;
    }
    if (newCapacity > static_cast<size_t>(-1) - 1) {
        // The buffer plus its terminator would overflow a size_t.
        AllocateMemory(static_cast<size_t>(-1));
        return;
    }
    char* newCharacters = static_cast<char*>(AllocateMemory(newCapacity + 1));
    if (characterCount > 0) {
        memcpy(newCharacters, characters, characterCount);
    }
    newCharacters[characterCount] = '\0';
    FreeMemory(characters);
    characters = newCharacters;
    characterCapacity = newCapacity;
}

void String::AppendBytes(const char* text, size_t byteCount) {
    if (text == nullptr || byteCount == 0) {
        return;
    }
    // The source may point into our own buffer, which ReserveForCount may free: remember its offset.
    const bool isOwnText = characters != nullptr && text >= characters && text <= characters + characterCount;
    const size_t ownOffset = isOwnText ? static_cast<size_t>(text - characters) : 0;
    ReserveForCount(characterCount + byteCount);
    const char* sourceText = isOwnText ? characters + ownOffset : text;
    memmove(characters + characterCount, sourceText, byteCount);
    characterCount += byteCount;
    characters[characterCount] = '\0';
}

bool operator==(const String& left, const String& right) noexcept {
    if (left.Length() != right.Length()) {
        return false;
    }
    return left.Length() == 0 || memcmp(left.Data(), right.Data(), left.Length()) == 0;
}

bool operator!=(const String& left, const String& right) noexcept {
    return !(left == right);
}

String operator+(const String& left, const String& right) {
    String result(left);
    result.Append(right);
    return result;
}

}  // namespace HarmonyMcp
