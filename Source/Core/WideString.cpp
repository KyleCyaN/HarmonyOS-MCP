#include "WideString.h"

#include <windows.h>

#include <limits.h>
#include <string.h>

#include "Memory.h"

namespace HarmonyMcp {

namespace {

const wchar_t* const emptyUnits = L"";

}  // namespace

WideString::WideString(const String& utf8Text) {
    const size_t byteCount = utf8Text.Length();
    if (byteCount == 0) {
        return;
    }
    if (byteCount > static_cast<size_t>(INT_MAX)) {
        AllocateMemory(static_cast<size_t>(-1));
        return;
    }
    int wideLength = MultiByteToWideChar(CP_UTF8, 0, utf8Text.Data(),
        static_cast<int>(byteCount), nullptr, 0);
    if (wideLength <= 0) {
        return;
    }
    ReserveForCount(static_cast<size_t>(wideLength));
    int convertedLength = MultiByteToWideChar(CP_UTF8, 0, utf8Text.Data(),
        static_cast<int>(byteCount), units, wideLength);
    if (convertedLength <= 0) {
        return;
    }
    unitCount = static_cast<size_t>(convertedLength);
    units[unitCount] = L'\0';
}

WideString::WideString(const wchar_t* text, size_t textLength) {
    if (text == nullptr || textLength == 0) {
        return;
    }
    ReserveForCount(textLength);
    memcpy(units, text, textLength * sizeof(wchar_t));
    unitCount = textLength;
    units[unitCount] = L'\0';
}

WideString::WideString(const WideString& other) {
    if (other.unitCount > 0) {
        ReserveForCount(other.unitCount);
        memcpy(units, other.units, other.unitCount * sizeof(wchar_t));
        unitCount = other.unitCount;
        units[unitCount] = L'\0';
    }
}

WideString::WideString(WideString&& other) noexcept
    : units(other.units), unitCount(other.unitCount), unitCapacity(other.unitCapacity) {
    other.units = nullptr;
    other.unitCount = 0;
    other.unitCapacity = 0;
}

WideString& WideString::operator=(const WideString& other) {
    if (this != &other) {
        WideString copy(other);
        Swap(*this, copy);
    }
    return *this;
}

WideString& WideString::operator=(WideString&& other) noexcept {
    if (this != &other) {
        FreeMemory(units);
        units = other.units;
        unitCount = other.unitCount;
        unitCapacity = other.unitCapacity;
        other.units = nullptr;
        other.unitCount = 0;
        other.unitCapacity = 0;
    }
    return *this;
}

WideString::~WideString() {
    FreeMemory(units);
}

const wchar_t* WideString::Data() const noexcept {
    return units != nullptr ? units : emptyUnits;
}

wchar_t* WideString::MutableData() {
    ReserveForCount(unitCount);
    return units;
}

size_t WideString::Length() const noexcept {
    return unitCount;
}

bool WideString::IsEmpty() const noexcept {
    return unitCount == 0;
}

void WideString::Append(const wchar_t* text, size_t textLength) {
    if (text == nullptr || textLength == 0) {
        return;
    }
    // The source may point into our own buffer, which ReserveForCount may free: remember its offset.
    const bool isOwnText = units != nullptr && text >= units && text <= units + unitCount;
    const size_t ownOffset = isOwnText ? static_cast<size_t>(text - units) : 0;
    ReserveForCount(unitCount + textLength);
    const wchar_t* sourceText = isOwnText ? units + ownOffset : text;
    memmove(units + unitCount, sourceText, textLength * sizeof(wchar_t));
    unitCount += textLength;
    units[unitCount] = L'\0';
}

String WideString::ToUtf8() const {
    return WideToUtf8(Data(), unitCount);
}

void WideString::ReserveForCount(size_t minimumLength) {
    size_t neededLength = minimumLength > unitCount ? minimumLength : unitCount;
    if (units != nullptr && unitCapacity >= neededLength) {
        return;
    }
    size_t newCapacity = unitCapacity == 0 ? 15 : unitCapacity * 2;
    if (newCapacity < neededLength) {
        newCapacity = neededLength;
    }
    const size_t maximumUnits = static_cast<size_t>(-1) / sizeof(wchar_t) - 1;
    if (newCapacity > maximumUnits) {
        // The buffer plus its terminator would overflow a size_t.
        AllocateMemory(static_cast<size_t>(-1));
        return;
    }
    wchar_t* newUnits = static_cast<wchar_t*>(AllocateMemory((newCapacity + 1) * sizeof(wchar_t)));
    if (unitCount > 0) {
        memcpy(newUnits, units, unitCount * sizeof(wchar_t));
    }
    newUnits[unitCount] = L'\0';
    FreeMemory(units);
    units = newUnits;
    unitCapacity = newCapacity;
}

String WideToUtf8(const wchar_t* text, size_t unitCount) {
    if (text == nullptr || unitCount == 0) {
        return String();
    }
    if (unitCount > static_cast<size_t>(INT_MAX)) {
        AllocateMemory(static_cast<size_t>(-1));
        return String();
    }
    int utf8Length = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(unitCount),
        nullptr, 0, nullptr, nullptr);
    if (utf8Length <= 0) {
        return String();
    }
    Array<char> buffer;
    buffer.Reserve(static_cast<size_t>(utf8Length));
    int convertedLength = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(unitCount),
        buffer.Data(), utf8Length, nullptr, nullptr);
    if (convertedLength <= 0) {
        return String();
    }
    return String(buffer.Data(), static_cast<size_t>(convertedLength));
}

bool IsValidUtf8(const String& text) noexcept {
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(text.Data());
    const size_t byteCount = text.Length();
    size_t index = 0;
    while (index < byteCount) {
        size_t remaining = byteCount - index;
        unsigned char lead = bytes[index];
        if (lead <= 0x7F) {
            index += 1;
            continue;
        }
        if (lead >= 0xC2 && lead <= 0xDF) {
            if (remaining < 2 || bytes[index + 1] < 0x80 || bytes[index + 1] > 0xBF) {
                return false;
            }
            index += 2;
            continue;
        }
        if (lead == 0xE0) {
            if (remaining < 3 || bytes[index + 1] < 0xA0 || bytes[index + 1] > 0xBF
                || bytes[index + 2] < 0x80 || bytes[index + 2] > 0xBF) {
                return false;
            }
            index += 3;
            continue;
        }
        if ((lead >= 0xE1 && lead <= 0xEC) || (lead >= 0xEE && lead <= 0xEF)) {
            if (remaining < 3 || bytes[index + 1] < 0x80 || bytes[index + 1] > 0xBF
                || bytes[index + 2] < 0x80 || bytes[index + 2] > 0xBF) {
                return false;
            }
            index += 3;
            continue;
        }
        if (lead == 0xED) {
            // ED A0..BF would encode a surrogate.
            if (remaining < 3 || bytes[index + 1] < 0x80 || bytes[index + 1] > 0x9F
                || bytes[index + 2] < 0x80 || bytes[index + 2] > 0xBF) {
                return false;
            }
            index += 3;
            continue;
        }
        if (lead == 0xF0) {
            if (remaining < 4 || bytes[index + 1] < 0x90 || bytes[index + 1] > 0xBF
                || bytes[index + 2] < 0x80 || bytes[index + 2] > 0xBF
                || bytes[index + 3] < 0x80 || bytes[index + 3] > 0xBF) {
                return false;
            }
            index += 4;
            continue;
        }
        if (lead >= 0xF1 && lead <= 0xF3) {
            if (remaining < 4 || bytes[index + 1] < 0x80 || bytes[index + 1] > 0xBF
                || bytes[index + 2] < 0x80 || bytes[index + 2] > 0xBF
                || bytes[index + 3] < 0x80 || bytes[index + 3] > 0xBF) {
                return false;
            }
            index += 4;
            continue;
        }
        if (lead == 0xF4) {
            // F4 90..BF would exceed U+10FFFF.
            if (remaining < 4 || bytes[index + 1] < 0x80 || bytes[index + 1] > 0x8F
                || bytes[index + 2] < 0x80 || bytes[index + 2] > 0xBF
                || bytes[index + 3] < 0x80 || bytes[index + 3] > 0xBF) {
                return false;
            }
            index += 4;
            continue;
        }
        return false;
    }
    return true;
}

String DecodeConsoleText(const String& bytes) {
    if (bytes.IsEmpty() || IsValidUtf8(bytes)) {
        return bytes;
    }
    if (bytes.Length() > static_cast<size_t>(INT_MAX)) {
        AllocateMemory(static_cast<size_t>(-1));
        return String();
    }
    int wideLength = MultiByteToWideChar(CP_ACP, 0, bytes.Data(),
        static_cast<int>(bytes.Length()), nullptr, 0);
    if (wideLength <= 0) {
        return String();
    }
    Array<wchar_t> wideBuffer;
    wideBuffer.Reserve(static_cast<size_t>(wideLength));
    int convertedLength = MultiByteToWideChar(CP_ACP, 0, bytes.Data(),
        static_cast<int>(bytes.Length()), wideBuffer.Data(), wideLength);
    if (convertedLength <= 0) {
        return String();
    }
    return WideToUtf8(wideBuffer.Data(), static_cast<size_t>(convertedLength));
}

}  // namespace HarmonyMcp
