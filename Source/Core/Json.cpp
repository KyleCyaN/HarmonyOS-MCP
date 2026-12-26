#include "Core/Json.h"

#include "Core/Memory.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace HarmonyMcp {

namespace {

constexpr int64_t maxExactDoubleInteger = 9007199254740992LL;  // 2^53

const char replacementBytes[3] = { '\xEF', '\xBF', '\xBD' };

bool IsFinite(double value) noexcept {
    return isfinite(value);
}

struct JsonOutput {
    String text;
    size_t limit;
    bool overflow = false;

    void Append(const char* data, size_t count) {
        if (overflow || count > limit - text.Length()) {
            overflow = true;
            return;
        }
        text.Append(data, count);
    }
    void Append(const String& data) { Append(data.Data(), data.Length()); }
    void AppendCharacter(char byte) {
        if (!overflow && text.Length() < limit) {
            text.AppendCharacter(byte);
        } else {
            overflow = true;
        }
    }
};

void AppendControlEscape(JsonOutput& output, uint8_t byte) {
    char characters[7];
    characters[0] = '\\';
    characters[1] = 'u';
    characters[2] = '0';
    characters[3] = '0';
    characters[4] = "0123456789abcdef"[(byte >> 4) & 0x0F];
    characters[5] = "0123456789abcdef"[byte & 0x0F];
    characters[6] = '\0';
    output.Append(characters, 6);
}

// Returns the length of a valid UTF-8 sequence starting at index, or 0 when invalid.
size_t ValidUtf8Length(const String& text, size_t index) noexcept {
    uint8_t first = static_cast<uint8_t>(text[index]);
    size_t remaining = text.Length() - index;
    if (first < 0x80) {
        return 1;
    }
    if (first >= 0xC2 && first <= 0xDF) {
        if (remaining < 2) {
            return 0;
        }
        uint8_t second = static_cast<uint8_t>(text[index + 1]);
        return (second >= 0x80 && second <= 0xBF) ? 2 : 0;
    }
    if (first >= 0xE0 && first <= 0xEF) {
        if (remaining < 3) {
            return 0;
        }
        uint8_t second = static_cast<uint8_t>(text[index + 1]);
        uint8_t third = static_cast<uint8_t>(text[index + 2]);
        if (third < 0x80 || third > 0xBF) {
            return 0;
        }
        if (first == 0xE0) {
            return (second >= 0xA0 && second <= 0xBF) ? 3 : 0;
        }
        if (first == 0xED) {
            return (second >= 0x80 && second <= 0x9F) ? 3 : 0;
        }
        return (second >= 0x80 && second <= 0xBF) ? 3 : 0;
    }
    if (first >= 0xF0 && first <= 0xF4) {
        if (remaining < 4) {
            return 0;
        }
        uint8_t second = static_cast<uint8_t>(text[index + 1]);
        uint8_t third = static_cast<uint8_t>(text[index + 2]);
        uint8_t fourth = static_cast<uint8_t>(text[index + 3]);
        if (third < 0x80 || third > 0xBF || fourth < 0x80 || fourth > 0xBF) {
            return 0;
        }
        if (first == 0xF0) {
            return (second >= 0x90 && second <= 0xBF) ? 4 : 0;
        }
        if (first == 0xF4) {
            return (second >= 0x80 && second <= 0x8F) ? 4 : 0;
        }
        return (second >= 0x80 && second <= 0xBF) ? 4 : 0;
    }
    return 0;
}

void AppendEscapedText(JsonOutput& output, const String& text) {
    if (text.Length() > output.limit - output.text.Length()) {
        output.overflow = true;
        return;
    }
    output.AppendCharacter('"');
    size_t index = 0;
    while (index < text.Length() && !output.overflow) {
        uint8_t byte = static_cast<uint8_t>(text[index]);
        if (byte < 0x80) {
            switch (byte) {
                case '"':
                    output.Append("\\\"", 2);
                    break;
                case '\\':
                    output.Append("\\\\", 2);
                    break;
                case '\b':
                    output.Append("\\b", 2);
                    break;
                case '\f':
                    output.Append("\\f", 2);
                    break;
                case '\n':
                    output.Append("\\n", 2);
                    break;
                case '\r':
                    output.Append("\\r", 2);
                    break;
                case '\t':
                    output.Append("\\t", 2);
                    break;
                default:
                    if (byte < 0x20 || byte == 0x7F) {
                        AppendControlEscape(output, byte);
                    } else {
                        output.AppendCharacter(static_cast<char>(byte));
                    }
                    break;
            }
            ++index;
            continue;
        }
        size_t length = ValidUtf8Length(text, index);
        if (length == 0) {
            output.Append(replacementBytes, 3);
            ++index;
        } else {
            output.Append(text.Data() + index, length);
            index += length;
        }
    }
    output.AppendCharacter('"');
}

String FormatDouble(double value) {
    if (!IsFinite(value)) {
        return String("null");
    }
    const char* formats[3] = { "%.15g", "%.16g", "%.17g" };
    char buffer[64];
    const char* formatted = nullptr;
    for (size_t i = 0; i < 3; ++i) {
        int written = snprintf(buffer, sizeof(buffer), formats[i], value);
        if (written < 0 || static_cast<size_t>(written) >= sizeof(buffer)) {
            continue;
        }
        if (strtod(buffer, nullptr) == value) {
            formatted = buffer;
            break;
        }
    }
    if (formatted == nullptr) {
        snprintf(buffer, sizeof(buffer), "%.17g", value);
        formatted = buffer;
    }
    String text(formatted);
    if (text.IndexOf(".") == String::notFound && text.IndexOf("e") == String::notFound && text.IndexOf("E") == String::notFound) {
        text.Append(".0", 2);
    }
    return text;
}

void SerializeDouble(double value, JsonOutput& output) {
    output.Append(FormatDouble(value));
}

void SerializeCompact(const JsonValue& value, JsonOutput& output) {
    switch (value.Kind()) {
        case JsonKind::Null:
            output.Append("null", 4);
            break;
        case JsonKind::Boolean:
            if (value.AsBoolean()) {
                output.Append("true", 4);
            } else {
                output.Append("false", 5);
            }
            break;
        case JsonKind::Integer: {
            char buffer[32];
            int written = snprintf(buffer, sizeof(buffer), "%lld", static_cast<long long>(value.AsInteger()));
            if (written < 0) {
                break;
            }
            output.Append(buffer, static_cast<size_t>(written));
            break;
        }
        case JsonKind::Double:
            SerializeDouble(value.AsDouble(), output);
            break;
        case JsonKind::Text:
            AppendEscapedText(output, value.AsText());
            break;
        case JsonKind::Array:
            output.AppendCharacter('[');
            for (size_t index = 0; index < value.Count() && !output.overflow; ++index) {
                if (index > 0) {
                    output.AppendCharacter(',');
                }
                SerializeCompact(value.ItemAt(index), output);
            }
            output.AppendCharacter(']');
            break;
        case JsonKind::Object:
            output.AppendCharacter('{');
            for (size_t index = 0; index < value.Count() && !output.overflow; ++index) {
                const JsonMember& member = value.MemberAt(index);
                if (index > 0) {
                    output.AppendCharacter(',');
                }
                AppendEscapedText(output, member.name);
                output.AppendCharacter(':');
                SerializeCompact(member.value, output);
            }
            output.AppendCharacter('}');
            break;
    }
}

void AppendIndent(JsonOutput& output, size_t depth) {
    for (size_t i = 0; i < depth; ++i) {
        output.Append("  ", 2);
    }
}

void SerializePrettyValue(const JsonValue& value, size_t depth, JsonOutput& output) {
    switch (value.Kind()) {
        case JsonKind::Array:
            if (value.Count() == 0) {
                output.Append("[]", 2);
                break;
            }
            output.AppendCharacter('[');
            output.AppendCharacter('\n');
            for (size_t index = 0; index < value.Count() && !output.overflow; ++index) {
                AppendIndent(output, depth + 1);
                SerializePrettyValue(value.ItemAt(index), depth + 1, output);
                if (index + 1 < value.Count()) {
                    output.AppendCharacter(',');
                }
                output.AppendCharacter('\n');
            }
            AppendIndent(output, depth);
            output.AppendCharacter(']');
            break;
        case JsonKind::Object:
            if (value.Count() == 0) {
                output.Append("{}", 2);
                break;
            }
            output.AppendCharacter('{');
            output.AppendCharacter('\n');
            for (size_t index = 0; index < value.Count() && !output.overflow; ++index) {
                const JsonMember& item = value.MemberAt(index);
                AppendIndent(output, depth + 1);
                AppendEscapedText(output, item.name);
                output.Append(": ", 2);
                SerializePrettyValue(item.value, depth + 1, output);
                if (index + 1 < value.Count()) {
                    output.AppendCharacter(',');
                }
                output.AppendCharacter('\n');
            }
            AppendIndent(output, depth);
            output.AppendCharacter('}');
            break;
        default:
            SerializeCompact(value, output);
            break;
    }
}

}  // namespace

JsonValue::JsonValue() noexcept
    : kind(JsonKind::Null), booleanValue(false), integerValue(0), doubleValue(0.0), textValue(), items(), members() {
}

JsonValue::JsonValue(const JsonValue& other)
    : kind(other.kind), booleanValue(other.booleanValue), integerValue(other.integerValue), doubleValue(other.doubleValue),
      textValue(other.textValue), items(other.items), members(other.members) {
}

JsonValue::JsonValue(JsonValue&& other) noexcept
    : kind(other.kind), booleanValue(other.booleanValue), integerValue(other.integerValue), doubleValue(other.doubleValue),
      textValue(Move(other.textValue)), items(Move(other.items)), members(Move(other.members)) {
    other.Reset();
}

JsonValue& JsonValue::operator=(const JsonValue& other) {
    if (this != &other) {
        JsonValue copy(other);
        *this = Move(copy);
    }
    return *this;
}

JsonValue& JsonValue::operator=(JsonValue&& other) noexcept {
    if (this != &other) {
        kind = other.kind;
        booleanValue = other.booleanValue;
        integerValue = other.integerValue;
        doubleValue = other.doubleValue;
        textValue = Move(other.textValue);
        items = Move(other.items);
        members = Move(other.members);
        other.Reset();
    }
    return *this;
}

JsonValue::~JsonValue() = default;

void JsonValue::Reset() noexcept {
    kind = JsonKind::Null;
    booleanValue = false;
    integerValue = 0;
    doubleValue = 0.0;
    textValue.Clear();
    items.Clear();
    members.Clear();
}

JsonValue JsonValue::NewArray() {
    JsonValue result;
    result.kind = JsonKind::Array;
    return result;
}

JsonValue JsonValue::NewObject() {
    JsonValue result;
    result.kind = JsonKind::Object;
    return result;
}

JsonValue JsonValue::FromBoolean(bool value) {
    JsonValue result;
    result.kind = JsonKind::Boolean;
    result.booleanValue = value;
    return result;
}

JsonValue JsonValue::FromInteger(int64_t value) {
    JsonValue result;
    result.kind = JsonKind::Integer;
    result.integerValue = value;
    return result;
}

JsonValue JsonValue::FromDouble(double value) {
    JsonValue result;
    result.kind = JsonKind::Double;
    result.doubleValue = value;
    return result;
}

JsonValue JsonValue::FromText(const String& value) {
    JsonValue result;
    result.kind = JsonKind::Text;
    result.textValue = value;
    return result;
}

JsonKind JsonValue::Kind() const noexcept {
    return kind;
}

bool JsonValue::IsNull() const noexcept {
    return kind == JsonKind::Null;
}

bool JsonValue::IsText() const noexcept {
    return kind == JsonKind::Text;
}

bool JsonValue::IsInteger() const noexcept {
    return kind == JsonKind::Integer;
}

bool JsonValue::IsArray() const noexcept {
    return kind == JsonKind::Array;
}

bool JsonValue::IsObject() const noexcept {
    return kind == JsonKind::Object;
}

bool JsonValue::AsBoolean(bool fallback) const noexcept {
    return kind == JsonKind::Boolean ? booleanValue : fallback;
}

int64_t JsonValue::AsInteger(int64_t fallback) const noexcept {
    if (kind == JsonKind::Integer) {
        return integerValue;
    }
    if (kind == JsonKind::Double && IsFinite(doubleValue) && floor(doubleValue) == doubleValue &&
        doubleValue >= -static_cast<double>(maxExactDoubleInteger) && doubleValue <= static_cast<double>(maxExactDoubleInteger)) {
        return static_cast<int64_t>(doubleValue);
    }
    return fallback;
}

double JsonValue::AsDouble(double fallback) const noexcept {
    if (kind == JsonKind::Double) {
        return doubleValue;
    }
    if (kind == JsonKind::Integer) {
        return static_cast<double>(integerValue);
    }
    return fallback;
}

const String& JsonValue::AsText() const noexcept {
    static const String emptyText;
    return kind == JsonKind::Text ? textValue : emptyText;
}

size_t JsonValue::Count() const noexcept {
    if (kind == JsonKind::Array) {
        return items.Count();
    }
    if (kind == JsonKind::Object) {
        return members.Count();
    }
    return 0;
}

const JsonValue& JsonValue::ItemAt(size_t index) const noexcept {
    static const JsonValue nullValue;
    if (kind != JsonKind::Array || index >= items.Count()) {
        return nullValue;
    }
    return items[index];
}

const JsonMember& JsonValue::MemberAt(size_t index) const noexcept {
    return members[index];
}

void JsonValue::Push(const JsonValue& value) {
    JsonValue copy(value);
    Push(Move(copy));
}

void JsonValue::Push(JsonValue&& value) {
    if (kind != JsonKind::Array) {
        Reset();
        kind = JsonKind::Array;
    }
    items.Push(Move(value));
}

const JsonValue* JsonValue::Find(const String& name) const noexcept {
    if (kind != JsonKind::Object) {
        return nullptr;
    }
    for (size_t index = 0; index < members.Count(); ++index) {
        if (members[index].name == name) {
            return &members[index].value;
        }
    }
    return nullptr;
}

JsonValue* JsonValue::FindMutable(const String& name) noexcept {
    if (kind != JsonKind::Object) {
        return nullptr;
    }
    for (size_t index = 0; index < members.Count(); ++index) {
        if (members[index].name == name) {
            return &members[index].value;
        }
    }
    return nullptr;
}

void JsonValue::Set(const String& name, const JsonValue& value) {
    JsonValue copy(value);
    Set(name, Move(copy));
}

void JsonValue::Set(const String& name, JsonValue&& value) {
    if (kind != JsonKind::Object) {
        Reset();
        kind = JsonKind::Object;
    }
    for (size_t index = 0; index < members.Count(); ++index) {
        if (members[index].name == name) {
            members[index].value = Move(value);
            return;
        }
    }
    JsonMember member;
    member.name = name;
    member.value = Move(value);
    members.Push(Move(member));
}

void JsonValue::SetText(const String& name, const String& value) {
    Set(name, JsonValue::FromText(value));
}

void JsonValue::SetInteger(const String& name, int64_t value) {
    Set(name, JsonValue::FromInteger(value));
}

void JsonValue::SetBoolean(const String& name, bool value) {
    Set(name, JsonValue::FromBoolean(value));
}

String JsonValue::GetText(const String& name, const String& fallback) const {
    const JsonValue* found = Find(name);
    if (found == nullptr || !found->IsText()) {
        return fallback;
    }
    return found->AsText();
}

int64_t JsonValue::GetInteger(const String& name, int64_t fallback) const noexcept {
    const JsonValue* found = Find(name);
    if (found == nullptr) {
        return fallback;
    }
    return found->AsInteger(fallback);
}

bool JsonValue::GetBoolean(const String& name, bool fallback) const noexcept {
    const JsonValue* found = Find(name);
    if (found == nullptr) {
        return fallback;
    }
    return found->AsBoolean(fallback);
}

String JsonValue::Serialize() const {
    return SerializeWithin(SIZE_MAX);
}

String JsonValue::SerializePretty() const {
    return SerializeWithin(SIZE_MAX, true);
}

String JsonValue::SerializeWithin(size_t maximumBytes, bool pretty) const {
    JsonOutput output{String(), maximumBytes};
    if (pretty) {
        SerializePrettyValue(*this, 0, output);
    } else {
        SerializeCompact(*this, output);
    }
    return output.overflow ? String() : Move(output.text);
}

namespace {

class JsonParser {
public:
    JsonParser(const String& sourceText, JsonParseError& parseError, const JsonParseLimits& parseLimits)
        : source(sourceText), position(0), depth(0), error(parseError), limits(parseLimits) {
        SkipByteOrderMark();
    }

    bool ParseDocument(JsonValue& output) {
        SkipWhitespace();
        if (!ParseValue(output)) {
            return false;
        }
        SkipWhitespace();
        if (position < source.Length()) {
            return Fail("trailing characters after value", position);
        }
        return true;
    }

private:
    const String& source;
    size_t position;
    size_t depth;
    JsonParseError& error;
    const JsonParseLimits& limits;
    size_t valueCount = 0;

    void SkipByteOrderMark() {
        if (source.Length() >= 3 && static_cast<uint8_t>(source[0]) == 0xEF && static_cast<uint8_t>(source[1]) == 0xBB &&
            static_cast<uint8_t>(source[2]) == 0xBF) {
            position = 3;
        }
    }

    static bool IsWhitespace(char character) noexcept {
        return character == ' ' || character == '\t' || character == '\n' || character == '\r';
    }

    void SkipWhitespace() noexcept {
        while (position < source.Length() && IsWhitespace(source[position])) {
            ++position;
        }
    }

    bool Fail(const char* message, size_t offset) {
        error.byteOffset = offset;
        error.message = String(message);
        return false;
    }

    bool ParseValue(JsonValue& output) {
        SkipWhitespace();
        if (valueCount >= limits.maximumValues) {
            return Fail("too many JSON values", position);
        }
        ++valueCount;
        if (position >= source.Length()) {
            return Fail("unexpected end of input", position);
        }
        char character = source[position];
        switch (character) {
            case '{':
                return ParseObject(output);
            case '[':
                return ParseArray(output);
            case '"': {
                String text;
                if (!ParseString(text)) {
                    return false;
                }
                output = JsonValue::FromText(text);
                return true;
            }
            case 't':
                return ParseLiteral("true", 4, JsonValue::FromBoolean(true), output);
            case 'f':
                return ParseLiteral("false", 5, JsonValue::FromBoolean(false), output);
            case 'n':
                return ParseLiteral("null", 4, JsonValue(), output);
            default:
                if (character == '-' || (character >= '0' && character <= '9')) {
                    return ParseNumber(output);
                }
                return Fail("unexpected character", position);
        }
    }

    bool ParseLiteral(const char* literal, size_t length, JsonValue value, JsonValue& output) {
        for (size_t index = 0; index < length; ++index) {
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] != literal[index]) {
                return Fail("unexpected character", position);
            }
            ++position;
        }
        output = Move(value);
        return true;
    }

    bool ParseObject(JsonValue& output) {
        if (depth >= 128) {
            return Fail("nesting too deep", position);
        }
        ++depth;
        ++position;
        JsonValue result = JsonValue::NewObject();
        SkipWhitespace();
        if (position >= source.Length()) {
            return Fail("unexpected end of input", position);
        }
        if (source[position] == '}') {
            ++position;
            --depth;
            output = Move(result);
            return true;
        }
        size_t memberCount = 0;
        for (;;) {
            SkipWhitespace();
            if (memberCount >= limits.maximumObjectMembers) {
                return Fail("too many JSON object members", position);
            }
            ++memberCount;
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] != '"') {
                return Fail("expected member name", position);
            }
            String name;
            if (!ParseString(name)) {
                return false;
            }
            SkipWhitespace();
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] != ':') {
                return Fail("expected ':'", position);
            }
            ++position;
            JsonValue memberValue;
            if (!ParseValue(memberValue)) {
                return false;
            }
            result.Set(name, Move(memberValue));
            SkipWhitespace();
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] == ',') {
                ++position;
                continue;
            }
            if (source[position] == '}') {
                ++position;
                --depth;
                output = Move(result);
                return true;
            }
            return Fail("expected ',' or '}'", position);
        }
    }

    bool ParseArray(JsonValue& output) {
        if (depth >= 128) {
            return Fail("nesting too deep", position);
        }
        ++depth;
        ++position;
        JsonValue result = JsonValue::NewArray();
        SkipWhitespace();
        if (position >= source.Length()) {
            return Fail("unexpected end of input", position);
        }
        if (source[position] == ']') {
            ++position;
            --depth;
            output = Move(result);
            return true;
        }
        for (;;) {
            JsonValue item;
            if (!ParseValue(item)) {
                return false;
            }
            result.Push(Move(item));
            SkipWhitespace();
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            if (source[position] == ',') {
                ++position;
                continue;
            }
            if (source[position] == ']') {
                ++position;
                --depth;
                output = Move(result);
                return true;
            }
            return Fail("expected ',' or ']'", position);
        }
    }

    bool ParseString(String& output) {
        ++position;
        for (;;) {
            if (position >= source.Length()) {
                return Fail("unexpected end of input", position);
            }
            uint8_t character = static_cast<uint8_t>(source[position]);
            if (character == '"') {
                ++position;
                return true;
            }
            if (character < 0x20) {
                return Fail("control character in string", position);
            }
            if (character >= 0x80) {
                const size_t length = ValidUtf8Length(source, position);
                if (length == 0) {
                    return Fail("invalid UTF-8 in string", position);
                }
                output.Append(source.Data() + position, length);
                position += length;
                continue;
            }
            if (character != '\\') {
                output.AppendCharacter(static_cast<char>(character));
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
                case '"':
                case '\\':
                case '/':
                    output.AppendCharacter(escaped);
                    ++position;
                    break;
                case 'b':
                    output.AppendCharacter('\b');
                    ++position;
                    break;
                case 'f':
                    output.AppendCharacter('\f');
                    ++position;
                    break;
                case 'n':
                    output.AppendCharacter('\n');
                    ++position;
                    break;
                case 'r':
                    output.AppendCharacter('\r');
                    ++position;
                    break;
                case 't':
                    output.AppendCharacter('\t');
                    ++position;
                    break;
                case 'u': {
                    ++position;
                    uint32_t codePoint = 0;
                    if (!ParseHex4(escapeOffset, codePoint)) {
                        return false;
                    }
                    const bool surrogate = codePoint >= 0xD800 && codePoint <= 0xDFFF;
                    if (codePoint >= 0xD800 && codePoint <= 0xDBFF) {
                        bool hasFollowingEscape = position + 1 < source.Length() && source[position] == '\\' && source[position + 1] == 'u';
                        if (hasFollowingEscape) {
                            // Peek the next escape; keep it only if it is a low surrogate.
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
                    if (limits.rejectUnpairedSurrogates && surrogate && codePoint == 0xFFFD) {
                        return Fail("unpaired Unicode surrogate", escapeOffset);
                    }
                    AppendCodePoint(output, codePoint);
                    break;
                }
                default:
                    return Fail("invalid escape sequence", escapeOffset);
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

    bool ParseHex4(size_t escapeOffset, uint32_t& value) {
        value = 0;
        for (size_t i = 0; i < 4; ++i) {
            if (position >= source.Length()) {
                return Fail("invalid unicode escape", position);
            }
            int digit = HexDigit(source[position]);
            if (digit < 0) {
                return Fail("invalid unicode escape", escapeOffset);
            }
            value = (value << 4) | static_cast<uint32_t>(digit);
            ++position;
        }
        return true;
    }

    static void AppendCodePoint(String& output, uint32_t codePoint) {
        if (codePoint < 0x80) {
            output.AppendCharacter(static_cast<char>(codePoint));
        } else if (codePoint < 0x800) {
            output.AppendCharacter(static_cast<char>(0xC0 | (codePoint >> 6)));
            output.AppendCharacter(static_cast<char>(0x80 | (codePoint & 0x3F)));
        } else if (codePoint < 0x10000) {
            output.AppendCharacter(static_cast<char>(0xE0 | (codePoint >> 12)));
            output.AppendCharacter(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            output.AppendCharacter(static_cast<char>(0x80 | (codePoint & 0x3F)));
        } else {
            output.AppendCharacter(static_cast<char>(0xF0 | (codePoint >> 18)));
            output.AppendCharacter(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
            output.AppendCharacter(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            output.AppendCharacter(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
    }

    bool ParseNumber(JsonValue& output) {
        size_t start = position;
        if (source[position] == '-') {
            ++position;
        }
        if (position >= source.Length() || source[position] < '0' || source[position] > '9') {
            return Fail("invalid number", start);
        }
        if (source[position] == '0') {
            ++position;
            if (position < source.Length() && source[position] >= '0' && source[position] <= '9') {
                return Fail("invalid number", start);
            }
        } else {
            while (position < source.Length() && source[position] >= '0' && source[position] <= '9') {
                ++position;
            }
        }
        bool isInteger = true;
        if (position < source.Length() && source[position] == '.') {
            isInteger = false;
            ++position;
            if (position >= source.Length() || source[position] < '0' || source[position] > '9') {
                return Fail("invalid number", start);
            }
            while (position < source.Length() && source[position] >= '0' && source[position] <= '9') {
                ++position;
            }
        }
        if (position < source.Length() && (source[position] == 'e' || source[position] == 'E')) {
            isInteger = false;
            ++position;
            if (position < source.Length() && (source[position] == '+' || source[position] == '-')) {
                ++position;
            }
            if (position >= source.Length() || source[position] < '0' || source[position] > '9') {
                return Fail("invalid number", start);
            }
            while (position < source.Length() && source[position] >= '0' && source[position] <= '9') {
                ++position;
            }
        }
        if (isInteger) {
            int64_t integerValue = 0;
            if (String(source.Data() + start, position - start).ParseInteger(integerValue)) {
                output = JsonValue::FromInteger(integerValue);
                return true;
            }
        }
        char* end = nullptr;
        double numberValue = strtod(source.Data() + start, &end);
        if (end != source.Data() + position || !IsFinite(numberValue)) {
            return Fail("invalid number", start);
        }
        output = JsonValue::FromDouble(numberValue);
        return true;
    }
};

}  // namespace

bool ParseJson(const String& text, JsonValue& output, JsonParseError& error, const JsonParseLimits& limits) {
    output = JsonValue();
    error.byteOffset = 0;
    error.message = String();
    JsonParser parser(text, error, limits);
    JsonValue result;
    if (!parser.ParseDocument(result)) {
        output = JsonValue();
        return false;
    }
    output = Move(result);
    return true;
}

}  // namespace HarmonyMcp
