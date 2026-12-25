#pragma once

#include <stddef.h>

#include "String.h"

namespace HarmonyMcp {

class WideString {   // UTF-16 text for Windows API calls
public:
    WideString() noexcept = default;
    explicit WideString(const String& utf8Text);   // invalid UTF-8 becomes U+FFFD
    WideString(const wchar_t* text, size_t textLength);
    WideString(const WideString& other);
    WideString(WideString&& other) noexcept;
    WideString& operator=(const WideString& other);
    WideString& operator=(WideString&& other) noexcept;
    ~WideString();
    const wchar_t* Data() const noexcept;          // never nullptr, NUL-terminated
    wchar_t* MutableData();                        // writable buffer of Length() units plus terminator
    size_t Length() const noexcept;
    bool IsEmpty() const noexcept;
    void Append(const wchar_t* text, size_t textLength);
    String ToUtf8() const;
private:
    wchar_t* units = nullptr;
    size_t unitCount = 0;
    size_t unitCapacity = 0;

    void ReserveForCount(size_t minimumLength);
};

String WideToUtf8(const wchar_t* text, size_t unitCount);
bool IsValidUtf8(const String& text) noexcept;     // strict: rejects overlong forms, surrogates, > U+10FFFF
String DecodeConsoleText(const String& bytes);     // valid UTF-8 returned unchanged, otherwise decoded with CP_ACP

}  // namespace HarmonyMcp
