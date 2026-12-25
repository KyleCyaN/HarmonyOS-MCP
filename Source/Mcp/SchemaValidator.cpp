#include "Mcp/SchemaValidator.h"

namespace HarmonyMcp {

namespace {

bool IsNumberKind(const JsonValue& value) {
    const JsonKind kind = value.Kind();
    return kind == JsonKind::Integer || kind == JsonKind::Double;
}

bool MatchesType(const JsonValue& value, const String& typeName) {
    if (typeName == String("object")) {
        return value.IsObject();
    }
    if (typeName == String("array")) {
        return value.IsArray();
    }
    if (typeName == String("string")) {
        return value.IsText();
    }
    if (typeName == String("boolean")) {
        return value.Kind() == JsonKind::Boolean;
    }
    if (typeName == String("null")) {
        return value.IsNull();
    }
    if (typeName == String("integer")) {
        if (value.Kind() == JsonKind::Integer) {
            return true;
        }
        if (value.Kind() == JsonKind::Double) {
            return value.AsInteger(0) == value.AsInteger(1);
        }
        return false;
    }
    if (typeName == String("number")) {
        return IsNumberKind(value);
    }
    return false;
}

bool CheckType(const JsonValue* keyword, const JsonValue& value, const String& location, String& problem) {
    if (keyword == nullptr) {
        return true;
    }
    bool accepted = false;
    String typeList;
    if (keyword->IsText()) {
        typeList = keyword->AsText();
        accepted = MatchesType(value, typeList);
    } else if (keyword->IsArray()) {
        for (size_t i = 0; i < keyword->Count(); ++i) {
            const JsonValue& entry = keyword->ItemAt(i);
            if (!entry.IsText()) {
                continue;
            }
            if (i > 0) {
                typeList.Append(String(" or "));
            }
            typeList.Append(entry.AsText());
            if (MatchesType(value, entry.AsText())) {
                accepted = true;
            }
        }
    } else {
        return true;
    }
    if (accepted) {
        return true;
    }
    problem = String::Format("%s must be of type %s", location.Data(), typeList.Data());
    return false;
}

size_t CountCodePoints(const String& text) {
    const size_t length = text.Length();
    size_t count = 0;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xC0) != 0x80) {
            ++count;
        }
    }
    return count;
}

bool ValidateAt(const JsonValue& schema, const JsonValue& value, const String& location, String& problem);

bool ValidateObject(const JsonValue& schema, const JsonValue& value, const String& location, String& problem) {
    const JsonValue* required = schema.Find(String("required"));
    if (required != nullptr && required->IsArray()) {
        for (size_t i = 0; i < required->Count(); ++i) {
            const JsonValue& entry = required->ItemAt(i);
            if (!entry.IsText()) {
                continue;
            }
            if (value.Find(entry.AsText()) == nullptr) {
                problem = String::Format("%s.%s is required", location.Data(), entry.AsText().Data());
                return false;
            }
        }
    }
    const JsonValue* properties = schema.Find(String("properties"));
    const JsonValue* additional = schema.Find(String("additionalProperties"));
    for (size_t i = 0; i < value.Count(); ++i) {
        const JsonMember& member = value.MemberAt(i);
        const JsonValue* propertySchema = properties != nullptr ? properties->Find(member.name) : nullptr;
        if (propertySchema != nullptr) {
            String memberLocation = location + String(".") + member.name;
            if (!ValidateAt(*propertySchema, member.value, memberLocation, problem)) {
                return false;
            }
            continue;
        }
        if (additional == nullptr) {
            continue;
        }
        if (additional->Kind() == JsonKind::Boolean && !additional->AsBoolean(true)) {
            problem = String::Format("%s.%s is not a known parameter", location.Data(), member.name.Data());
            return false;
        }
        if (additional->IsObject()) {
            String memberLocation = location + String(".") + member.name;
            if (!ValidateAt(*additional, member.value, memberLocation, problem)) {
                return false;
            }
        }
    }
    return true;
}

bool ValidateAt(const JsonValue& schema, const JsonValue& value, const String& location, String& problem) {
    if (!schema.IsObject()) {
        return true;
    }
    if (!CheckType(schema.Find(String("type")), value, location, problem)) {
        return false;
    }
    const JsonValue* enumKeyword = schema.Find(String("enum"));
    if (enumKeyword != nullptr && enumKeyword->IsArray()) {
        const String serializedValue = value.Serialize();
        bool found = false;
        for (size_t i = 0; i < enumKeyword->Count(); ++i) {
            if (enumKeyword->ItemAt(i).Serialize() == serializedValue) {
                found = true;
                break;
            }
        }
        if (!found) {
            problem = String::Format("%s must be one of %s", location.Data(), enumKeyword->Serialize().Data());
            return false;
        }
    }
    if (IsNumberKind(value)) {
        const JsonValue* minimum = schema.Find(String("minimum"));
        if (minimum != nullptr && IsNumberKind(*minimum) && value.AsDouble() < minimum->AsDouble()) {
            problem = String::Format("%s must be at least %s", location.Data(), minimum->Serialize().Data());
            return false;
        }
        const JsonValue* maximum = schema.Find(String("maximum"));
        if (maximum != nullptr && IsNumberKind(*maximum) && value.AsDouble() > maximum->AsDouble()) {
            problem = String::Format("%s must be at most %s", location.Data(), maximum->Serialize().Data());
            return false;
        }
    }
    if (value.IsText()) {
        const int64_t codePoints = static_cast<int64_t>(CountCodePoints(value.AsText()));
        const JsonValue* minLength = schema.Find(String("minLength"));
        if (minLength != nullptr && minLength->IsInteger() && codePoints < minLength->AsInteger()) {
            problem = String::Format("%s must have at least %s characters", location.Data(), minLength->Serialize().Data());
            return false;
        }
        const JsonValue* maxLength = schema.Find(String("maxLength"));
        if (maxLength != nullptr && maxLength->IsInteger() && codePoints > maxLength->AsInteger()) {
            problem = String::Format("%s must have at most %s characters", location.Data(), maxLength->Serialize().Data());
            return false;
        }
    }
    if (value.IsArray()) {
        const int64_t itemCount = static_cast<int64_t>(value.Count());
        const JsonValue* minItems = schema.Find(String("minItems"));
        if (minItems != nullptr && minItems->IsInteger() && itemCount < minItems->AsInteger()) {
            problem = String::Format("%s must have at least %s items", location.Data(), minItems->Serialize().Data());
            return false;
        }
        const JsonValue* maxItems = schema.Find(String("maxItems"));
        if (maxItems != nullptr && maxItems->IsInteger() && itemCount > maxItems->AsInteger()) {
            problem = String::Format("%s must have at most %s items", location.Data(), maxItems->Serialize().Data());
            return false;
        }
        const JsonValue* itemsKeyword = schema.Find(String("items"));
        if (itemsKeyword != nullptr && itemsKeyword->IsObject()) {
            for (size_t i = 0; i < value.Count(); ++i) {
                String itemLocation = String::Format("%s[%lld]", location.Data(), static_cast<long long>(i));
                if (!ValidateAt(*itemsKeyword, value.ItemAt(i), itemLocation, problem)) {
                    return false;
                }
            }
        }
    }
    if (value.IsObject()) {
        if (!ValidateObject(schema, value, location, problem)) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool ValidateJson(const JsonValue& schema, const JsonValue& value, String& problem) {
    problem.Clear();
    return ValidateAt(schema, value, String("arguments"), problem);
}

}  // namespace HarmonyMcp
