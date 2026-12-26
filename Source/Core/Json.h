#pragma once

#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

enum class JsonKind { Null, Boolean, Integer, Double, Text, Array, Object };

struct JsonMember;

class JsonValue {
public:
    JsonValue() noexcept;                       // null
    JsonValue(const JsonValue& other);
    JsonValue(JsonValue&& other) noexcept;      // source becomes null
    JsonValue& operator=(const JsonValue& other);
    JsonValue& operator=(JsonValue&& other) noexcept;
    ~JsonValue();

    static JsonValue NewArray();
    static JsonValue NewObject();
    static JsonValue FromBoolean(bool value);
    static JsonValue FromInteger(int64_t value);
    static JsonValue FromDouble(double value);
    static JsonValue FromText(const String& value);

    JsonKind Kind() const noexcept;
    bool IsNull() const noexcept;
    bool IsText() const noexcept;
    bool IsInteger() const noexcept;
    bool IsArray() const noexcept;
    bool IsObject() const noexcept;

    bool AsBoolean(bool fallback = false) const noexcept;
    int64_t AsInteger(int64_t fallback = 0) const noexcept;   // Integer, or a Double without fraction inside +/-2^53
    double AsDouble(double fallback = 0.0) const noexcept;    // Integer or Double
    const String& AsText() const noexcept;                    // empty string for other kinds

    size_t Count() const noexcept;                            // items or members, 0 for other kinds
    const JsonValue& ItemAt(size_t index) const noexcept;     // null value when out of range or not an array
    const JsonMember& MemberAt(size_t index) const noexcept;  // precondition: IsObject() and index < Count()
    void Push(const JsonValue& value);                        // a non-array becomes an empty array first
    void Push(JsonValue&& value);

    const JsonValue* Find(const String& name) const noexcept; // nullptr when missing or not an object
    JsonValue* FindMutable(const String& name) noexcept;
    void Set(const String& name, const JsonValue& value);     // a non-object becomes an empty object first; replaces in place, else appends
    void Set(const String& name, JsonValue&& value);
    void SetText(const String& name, const String& value);
    void SetInteger(const String& name, int64_t value);
    void SetBoolean(const String& name, bool value);

    String GetText(const String& name, const String& fallback = String()) const;       // fallback when missing or other kind
    int64_t GetInteger(const String& name, int64_t fallback = 0) const noexcept;
    bool GetBoolean(const String& name, bool fallback = false) const noexcept;

    String Serialize() const;        // one line, no spaces
    // Returns an empty string on overflow. Even JSON null serializes to four bytes.
    String SerializeWithin(size_t maximumBytes, bool pretty = false) const;
    String SerializePretty() const;  // two space indentation, "name": value

private:
    void Reset() noexcept;
    JsonKind kind;
    bool booleanValue;
    int64_t integerValue;
    double doubleValue;
    String textValue;
    Array<JsonValue> items;
    Array<JsonMember> members;
};

struct JsonMember {
    String name;
    JsonValue value;
};

struct JsonParseError {
    size_t byteOffset = 0;
    String message;
};

struct JsonParseLimits {
    size_t maximumValues = SIZE_MAX;           // includes containers and repeated object members
    size_t maximumObjectMembers = SIZE_MAX;    // per object, before duplicate names are merged
    bool rejectUnpairedSurrogates = false;
};

// Strict RFC 8259. On failure output is null and error is filled.
bool ParseJson(const String& text, JsonValue& output, JsonParseError& error, const JsonParseLimits& limits = {});

}  // namespace HarmonyMcp
