#include "Core/Json5.h"

#include "Core/Memory.h"

#include <stdlib.h>

namespace HarmonyMcp {

namespace {

constexpr size_t maximumNesting = 128;

class Json5Reader {
public:
    Json5Reader(const String& sourceText, JsonParseError& parseError)
        : source(sourceText), position(0), nesting(0), failure(parseError) {
    }

    bool ReadDocument(JsonValue& value) {
        if (!ReadValue(value)) {
            return false;
        }
        if (!SkipSpace()) {
            return false;
        }
        if (position < source.Length()) {
            return Fail("trailing characters after value", position);
        }
        return true;
    }

private:
    const String& source;
    size_t position;
    size_t nesting;
    JsonParseError& failure;

    bool Fail(const char* message, size_t offset) {
        failure.byteOffset = offset;
        failure.message = String(message);
        return false;
    }

    static bool IsDigit(char character) noexcept {
        return character >= '0' && character <= '9';
    }

    static bool IsLetter(char character) noexcept {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
    }

    // ASCII word characters that may not follow a number.
    static bool IsNumberFollower(char character) noexcept {
        return IsLetter(character) || IsDigit(character) || character == '_' || character == '$';
    }

    bool WordEquals(size_t start, const char* word) const {
        return String(source.Data() + start, position - start) == String(word);
    }

    bool SkipSpace() {
        for (;;) {
            if (position >= source.Length()) {
                return true;
            }
            uint8_t byte = static_cast<uint8_t>(source[position]);
            if (byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n' || byte == '\v' || byte == '\f') {
                ++position;
                continue;
            }
            if (byte == 0xC2 && position + 1 < source.Length() && static_cast<uint8_t>(source[position + 1]) == 0xA0) {
                position += 2;
                continue;
            }
            if (byte == 0xEF && position + 2 < source.Length() && static_cast<uint8_t>(source[position + 1]) == 0xBB &&
                static_cast<uint8_t>(source[position + 2]) == 0xBF) {
                position += 3;
                continue;
            }
            if (byte == '/' && position + 1 < source.Length()) {
                if (source[position + 1] == '/') {
                    position += 2;
                    while (position < source.Length() && source[position] != '\n' && source[position] != '\r') {
                        ++position;
                    }
                    continue;
                }
                if (source[position + 1] == '*') {
                    size_t start = position;
                    position += 2;
                    bool closed = false;
                    while (position + 1 < source.Length()) {
                        if (source[position] == '*' && source[position + 1] == '/') {
                            position += 2;
                            closed = true;
                            break;
                        }
                        ++position;
                    }
                    if (!closed) {
                        return Fail("unfinished comment", start);
                    }
                    continue;
                }
            }
            return true;
        }
    }

    bool ReadValue(JsonValue& value) {
        if (!SkipSpace()) {
            return false;
        }
        if (position >= source.Length()) {
            return Fail("unexpected end of input", position);
        }
        char character = source[position];
        switch (character) {
            case '{':
                return ReadObject(value);
            case '[':
                return ReadArray(value);
            case '"':
            case '\'': {
                String text;
                if (!ReadText(text)) {
                    return false;
                }
                value = JsonValue::FromText(text);
                return true;
            }
            default:
                break;
        }
        if (IsDigit(character) || character == '+' || character == '-' || character == '.') {
            return ReadNumber(value);
        }
        if (!IsLetter(character)) {
            return Fail("unexpected character", position);
        }
        size_t start = position;
        while (position < source.Length() && IsLetter(source[position])) {
            ++position;
        }
        if (WordEquals(start, "true")) {
            value = JsonValue::FromBoolean(true);
            return true;
        }
        if (WordEquals(start, "false")) {
            value = JsonValue::FromBoolean(false);
            return true;
        }
        if (WordEquals(start, "null")) {
            value = JsonValue();
            return true;
        }
        if (WordEquals(start, "Infinity") || WordEquals(start, "NaN")) {
            return Fail("number is not supported", start);
        }
        return Fail("unexpected character", start);
    }

    bool ReadIdentifier(String& name) {
        size_t start = position;
        uint8_t first = static_cast<uint8_t>(source[position]);
        if (!IsLetter(static_cast<char>(first)) && first != '_' && first != '$' && first < 0x80) {
            return Fail("expected member name", start);
        }
        ++position;
        while (position < source.Length()) {
            char character = source[position];
            if (!IsLetter(character) && !IsDigit(character) && character != '_' && character != '$' &&
                static_cast<uint8_t>(character) < 0x80) {
                break;
            }
            ++position;
        }
        name = source.Substring(start, position - start);
        return true;
    }

    bool ReadObject(JsonValue& value) {
        if (nesting >= maximumNesting) {
            return Fail("nesting too deep", position);
        }
        ++nesting;
        ++position;
        JsonValue result = JsonValue::NewObject();
        for (;;) {
            if (!SkipSpace()) {
                return false;
            }
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] == '}') {
                ++position;
                --nesting;
                value = Move(result);
                return true;
            }
            String name;
            if (source[position] == '"' || source[position] == '\'') {
                if (!ReadText(name)) {
                    return false;
                }
            } else {
                if (!ReadIdentifier(name)) {
                    return false;
                }
            }
            if (!SkipSpace()) {
                return false;
            }
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] != ':') {
                return Fail("expected ':'", position);
            }
            ++position;
            JsonValue memberValue;
            if (!ReadValue(memberValue)) {
                return false;
            }
            result.Set(name, Move(memberValue));
            if (!SkipSpace()) {
                return false;
            }
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] == ',') {
                ++position;
                continue;
            }
            if (source[position] == '}') {
                ++position;
                --nesting;
                value = Move(result);
                return true;
            }
            return Fail("expected ',' or '}'", position);
        }
    }

    bool ReadArray(JsonValue& value) {
        if (nesting >= maximumNesting) {
            return Fail("nesting too deep", position);
        }
        ++nesting;
        ++position;
        JsonValue result = JsonValue::NewArray();
        for (;;) {
            if (!SkipSpace()) {
                return false;
            }
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] == ']') {
                ++position;
                --nesting;
                value = Move(result);
                return true;
            }
            JsonValue item;
            if (!ReadValue(item)) {
                return false;
            }
            result.Push(Move(item));
            if (!SkipSpace()) {
                return false;
            }
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] == ',') {
                ++position;
                continue;
            }
            if (source[position] == ']') {
                ++position;
                --nesting;
                value = Move(result);
                return true;
            }
            return Fail("expected ',' or ']'", position);
        }
    }

    bool ReadText(String& text) {
        char quote = source[position];
        ++position;
        for (;;) {
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            char character = source[position];
            if (character == quote) {
                ++position;
                return true;
            }
            if (character == '\n' || character == '\r') {
                return Fail("line end in string", position);
            }
            if (character != '\\') {
                text.AppendCharacter(character);
                ++position;
                continue;
            }
            size_t escapeOffset = position;
            ++position;
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            char escaped = source[position];
            switch (escaped) {
                case 'b':
                    text.AppendCharacter('\b');
                    ++position;
                    break;
                case 'f':
                    text.AppendCharacter('\f');
                    ++position;
                    break;
                case 'n':
                    text.AppendCharacter('\n');
                    ++position;
                    break;
                case 'r':
                    text.AppendCharacter('\r');
                    ++position;
                    break;
                case 't':
                    text.AppendCharacter('\t');
                    ++position;
                    break;
                case 'v':
                    text.AppendCharacter('\v');
                    ++position;
                    break;
                case '0':
                    if (position + 1 < source.Length() && IsDigit(source[position + 1])) {
                        return Fail("invalid escape sequence", escapeOffset);
                    }
                    text.AppendCharacter('\0');
                    ++position;
                    break;
                case 'x': {
                    ++position;
                    uint32_t codePoint = 0;
                    if (!ReadHexDigits(2, escapeOffset, codePoint)) {
                        return false;
                    }
                    AppendCodePoint(text, codePoint);
                    break;
                }
                case 'u': {
                    ++position;
                    uint32_t codePoint = 0;
                    if (!ReadHexDigits(4, escapeOffset, codePoint)) {
                        return false;
                    }
                    if (codePoint >= 0xD800 && codePoint <= 0xDBFF) {
                        bool hasFollowingEscape = position + 1 < source.Length() && source[position] == '\\' && source[position + 1] == 'u';
                        if (hasFollowingEscape) {
                            // Peek the next escape; keep it only when it is a low surrogate.
                            size_t lookahead = position + 2;
                            uint32_t lowCodePoint = 0;
                            bool lowIsValid = true;
                            for (size_t i = 0; i < 4; ++i) {
                                if (lookahead >= source.Length()) {
                                    lowIsValid = false;
                                    break;
                                }
                                int digit = HexDigit(source[lookahead]);
                                if (digit < 0) {
                                    lowIsValid = false;
                                    break;
                                }
                                lowCodePoint = (lowCodePoint << 4) | static_cast<uint32_t>(digit);
                                ++lookahead;
                            }
                            if (lowIsValid && lowCodePoint >= 0xDC00 && lowCodePoint <= 0xDFFF) {
                                position = lookahead;
                                codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (lowCodePoint - 0xDC00);
                            } else {
                                // Emit U+FFFD and let the second escape be parsed on its own.
                                codePoint = 0xFFFD;
                            }
                        } else {
                            codePoint = 0xFFFD;
                        }
                    } else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF) {
                        codePoint = 0xFFFD;
                    }
                    AppendCodePoint(text, codePoint);
                    break;
                }
                case '\r':
                    ++position;
                    if (position < source.Length() && source[position] == '\n') {
                        ++position;
                    }
                    break;
                case '\n':
                    ++position;
                    break;
                default:
                    if (escaped >= '1' && escaped <= '9') {
                        return Fail("invalid escape sequence", escapeOffset);
                    }
                    text.AppendCharacter(escaped);
                    ++position;
                    break;
            }
        }
    }

    static int HexDigit(char character) noexcept {
        if (character >= '0' && character <= '9') {
            return character - '0';
        }
        if (character >= 'a' && character <= 'f') {
            return character - 'a' + 10;
        }
        if (character >= 'A' && character <= 'F') {
            return character - 'A' + 10;
        }
        return -1;
    }

    bool ReadHexDigits(size_t count, size_t escapeOffset, uint32_t& value) {
        value = 0;
        for (size_t i = 0; i < count; ++i) {
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            int digit = HexDigit(source[position]);
            if (digit < 0) {
                return Fail("invalid escape sequence", escapeOffset);
            }
            value = (value << 4) | static_cast<uint32_t>(digit);
            ++position;
        }
        return true;
    }

    static void AppendCodePoint(String& text, uint32_t codePoint) {
        if (codePoint < 0x80) {
            text.AppendCharacter(static_cast<char>(codePoint));
        } else if (codePoint < 0x800) {
            text.AppendCharacter(static_cast<char>(0xC0 | (codePoint >> 6)));
            text.AppendCharacter(static_cast<char>(0x80 | (codePoint & 0x3F)));
        } else if (codePoint < 0x10000) {
            text.AppendCharacter(static_cast<char>(0xE0 | (codePoint >> 12)));
            text.AppendCharacter(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            text.AppendCharacter(static_cast<char>(0x80 | (codePoint & 0x3F)));
        } else {
            text.AppendCharacter(static_cast<char>(0xF0 | (codePoint >> 18)));
            text.AppendCharacter(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
            text.AppendCharacter(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            text.AppendCharacter(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
    }

    bool ReadNumber(JsonValue& value) {
        size_t start = position;
        if (source[position] == '+' || source[position] == '-') {
            bool negative = source[position] == '-';
            ++position;
            if (position >= source.Length()) {
                return Fail("invalid number", start);
            }
            if (IsLetter(source[position])) {
                size_t wordStart = position;
                while (position < source.Length() && IsLetter(source[position])) {
                    ++position;
                }
                if (WordEquals(wordStart, "Infinity") || WordEquals(wordStart, "NaN")) {
                    return Fail("number is not supported", start);
                }
                // A letter after the sign exists and is not a supported word: a letter follows the number.
                return Fail("invalid number", start);
            }
            return ReadNumberBody(start, negative, value);
        }
        return ReadNumberBody(start, false, value);
    }

    bool ReadNumberBody(size_t start, bool negative, JsonValue& value) {
        if (position + 1 < source.Length() && source[position] == '0' && (source[position + 1] == 'x' || source[position + 1] == 'X')) {
            size_t digitsStart = position + 2;
            size_t digitsEnd = digitsStart;
            while (digitsEnd < source.Length() && HexDigit(source[digitsEnd]) >= 0) {
                ++digitsEnd;
            }
            size_t digitsCount = digitsEnd - digitsStart;
            if (digitsCount < 1 || digitsCount > 15) {
                return Fail("invalid number", start);
            }
            if (digitsEnd < source.Length() && IsNumberFollower(source[digitsEnd])) {
                return Fail("invalid number", start);
            }
            uint64_t magnitude = 0;
            for (size_t i = digitsStart; i < digitsEnd; ++i) {
                magnitude = (magnitude << 4) | static_cast<uint64_t>(HexDigit(source[i]));
            }
            int64_t signedValue = static_cast<int64_t>(magnitude);
            if (negative) {
                signedValue = -signedValue;
            }
            position = digitsEnd;
            value = JsonValue::FromInteger(signedValue);
            return true;
        }

        size_t integerStart = position;
        while (position < source.Length() && IsDigit(source[position])) {
            ++position;
        }
        size_t integerDigits = position - integerStart;
        if (integerDigits > 1 && source[integerStart] == '0') {
            return Fail("invalid number", start);
        }
        size_t fractionStart = position;
        if (position < source.Length() && source[position] == '.') {
            ++position;
            while (position < source.Length() && IsDigit(source[position])) {
                ++position;
            }
        }
        size_t fractionDigits = position - fractionStart;
        if (fractionDigits > 0) {
            // The point itself counts as a digit for the "at least one digit" rule only when a digit follows.
            --fractionDigits;
        }
        if (integerDigits == 0 && fractionDigits == 0) {
            return Fail("invalid number", start);
        }
        bool hasPoint = fractionStart < position;
        bool hasExponent = false;
        if (position < source.Length() && (source[position] == 'e' || source[position] == 'E')) {
            hasExponent = true;
            ++position;
            if (position < source.Length() && (source[position] == '+' || source[position] == '-')) {
                ++position;
            }
            if (position >= source.Length() || !IsDigit(source[position])) {
                return Fail("invalid number", start);
            }
            while (position < source.Length() && IsDigit(source[position])) {
                ++position;
            }
        }
        if (position < source.Length() && IsNumberFollower(source[position])) {
            return Fail("invalid number", start);
        }
        size_t numberStart = source[start] == '+' ? start + 1 : start;
        if (!hasPoint && !hasExponent) {
            int64_t integerValue = 0;
            if (String(source.Data() + numberStart, position - numberStart).ParseInteger(integerValue)) {
                value = JsonValue::FromInteger(integerValue);
                return true;
            }
        }
        char* convertedEnd = nullptr;
        double numberValue = strtod(source.Data() + numberStart, &convertedEnd);
        if (convertedEnd != source.Data() + position) {
            return Fail("invalid number", start);
        }
        if (numberValue > 1.7976931348623157e308 || numberValue < -1.7976931348623157e308) {
            return Fail("invalid number", start);
        }
        value = JsonValue::FromDouble(numberValue);
        return true;
    }
};

}  // namespace

bool ParseJson5(const String& text, JsonValue& output, JsonParseError& error) {
    output = JsonValue();
    error.byteOffset = 0;
    error.message = String();
    Json5Reader reader(text, error);
    JsonValue result;
    if (!reader.ReadDocument(result)) {
        output = JsonValue();
        return false;
    }
    output = Move(result);
    return true;
}

}  // namespace HarmonyMcp
