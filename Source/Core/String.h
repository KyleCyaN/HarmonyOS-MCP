#pragma once

#include <stddef.h>
#include <stdint.h>

#include "Array.h"

namespace HarmonyMcp {

class String {
public:
    static constexpr size_t notFound = static_cast<size_t>(-1);
    String() noexcept = default;
    String(const char* text);                      // implicit on purpose; nullptr means empty
    String(const char* text, size_t byteCount);
    String(const String& other);
    String(String&& other) noexcept;
    String& operator=(const String& other);
    String& operator=(String&& other) noexcept;
    ~String();
    static String Format(const char* format, ...);
    static String FromInteger(int64_t value);
    const char* Data() const noexcept;             // never nullptr, always NUL-terminated
    size_t Length() const noexcept;                // bytes, may contain embedded NUL
    bool IsEmpty() const noexcept;
    char operator[](size_t index) const noexcept;
    void Reserve(size_t minimumLength);
    void Clear() noexcept;
    void Append(const String& text);
    void Append(const char* text);
    void Append(const char* text, size_t byteCount);
    void AppendCharacter(char character);
    bool Equals(const char* text, size_t byteCount) const noexcept;
    bool EqualsIgnoreCase(const String& other) const noexcept;   // ASCII only
    size_t IndexOf(const String& needle, size_t startIndex = 0) const noexcept;
    size_t LastIndexOf(char character) const noexcept;
    bool Contains(const String& needle) const noexcept;
    bool StartsWith(const String& prefix) const noexcept;
    bool EndsWith(const String& suffix) const noexcept;
    String Substring(size_t startIndex, size_t byteCount = notFound) const;  // clamps, never fails
    String Trim() const;                           // removes space, \t, \r, \n, \v, \f on both ends
    String ToLower() const;                        // ASCII only
    String Replace(const String& needle, const String& replacement) const;
    Array<String> Split(char separator) const;     // "a,,b" -> 3 items; "" -> 1 empty item
    Array<String> SplitLines() const;              // splits on \n, strips one trailing \r per line, no extra empty item after a final \n; "" -> 0 items
    bool ParseInteger(int64_t& value) const noexcept;  // whole string, optional leading '-', decimal, overflow -> false
private:
    char* characters = nullptr;
    size_t characterCount = 0;
    size_t characterCapacity = 0;                  // without the terminator

    void ReserveForCount(size_t minimumLength);
    void AppendBytes(const char* text, size_t byteCount);
};

bool operator==(const String& left, const String& right) noexcept;
bool operator!=(const String& left, const String& right) noexcept;
String operator+(const String& left, const String& right);

}  // namespace HarmonyMcp
