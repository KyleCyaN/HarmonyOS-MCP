#include "Core/Base64.h"

namespace HarmonyMcp {
namespace {

const char* const alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

bool IsSkipped(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

int DigitValue(char character) noexcept {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<int>(character - 'A');
    }
    if (character >= 'a' && character <= 'z') {
        return static_cast<int>(character - 'a') + 26;
    }
    if (character >= '0' && character <= '9') {
        return static_cast<int>(character - '0') + 52;
    }
    if (character == '+') {
        return 62;
    }
    if (character == '/') {
        return 63;
    }
    return -1;
}

}  // namespace

String EncodeBase64(const String& bytes) {
    String encoded;
    const size_t length = bytes.Length();
    encoded.Reserve((length + 2) / 3 * 4);
    size_t index = 0;
    while (index + 3 <= length) {
        const uint32_t block = (static_cast<uint32_t>(static_cast<unsigned char>(bytes[index])) << 16)
            | (static_cast<uint32_t>(static_cast<unsigned char>(bytes[index + 1])) << 8)
            | static_cast<uint32_t>(static_cast<unsigned char>(bytes[index + 2]));
        encoded.AppendCharacter(alphabet[(block >> 18) & 0x3F]);
        encoded.AppendCharacter(alphabet[(block >> 12) & 0x3F]);
        encoded.AppendCharacter(alphabet[(block >> 6) & 0x3F]);
        encoded.AppendCharacter(alphabet[block & 0x3F]);
        index += 3;
    }
    const size_t remaining = length - index;
    if (remaining == 1) {
        const uint32_t block = static_cast<uint32_t>(static_cast<unsigned char>(bytes[index])) << 16;
        encoded.AppendCharacter(alphabet[(block >> 18) & 0x3F]);
        encoded.AppendCharacter(alphabet[(block >> 12) & 0x3F]);
        encoded.AppendCharacter('=');
        encoded.AppendCharacter('=');
    } else if (remaining == 2) {
        const uint32_t block = (static_cast<uint32_t>(static_cast<unsigned char>(bytes[index])) << 16)
            | (static_cast<uint32_t>(static_cast<unsigned char>(bytes[index + 1])) << 8);
        encoded.AppendCharacter(alphabet[(block >> 18) & 0x3F]);
        encoded.AppendCharacter(alphabet[(block >> 12) & 0x3F]);
        encoded.AppendCharacter(alphabet[(block >> 6) & 0x3F]);
        encoded.AppendCharacter('=');
    }
    return encoded;
}

bool DecodeBase64(const String& text, String& bytes) {
    bytes.Clear();
    const size_t length = text.Length();
    int group[4] = { 0, 0, 0, 0 };
    size_t usedCount = 0;
    for (size_t index = 0; index < length; ++index) {
        const char character = text[index];
        if (IsSkipped(character)) {
            continue;
        }
        group[usedCount] = static_cast<int>(character);
        ++usedCount;
        if (usedCount < 4) {
            continue;
        }
        int digits[4] = { 0, 0, 0, 0 };
        // Padding may only be the last one or two characters of the whole text.
        size_t paddingIndex = 4;
        for (size_t i = 0; i < 4; ++i) {
            if (group[i] == '=') {
                paddingIndex = i;
                break;
            }
            digits[i] = DigitValue(static_cast<char>(group[i]));
            if (digits[i] < 0) {
                bytes.Clear();
                return false;
            }
        }
        if (paddingIndex < 2 || (paddingIndex == 2 && group[3] != '=')) {
            bytes.Clear();
            return false;
        }
        if (paddingIndex < 4) {
            for (size_t i = index + 1; i < length; ++i) {
                if (!IsSkipped(text[i])) {
                    bytes.Clear();
                    return false;
                }
            }
            const uint32_t block = (static_cast<uint32_t>(digits[0]) << 18)
                | (static_cast<uint32_t>(digits[1]) << 12)
                | (static_cast<uint32_t>(digits[2]) << 6)
                | static_cast<uint32_t>(digits[3]);
            bytes.AppendCharacter(static_cast<char>((block >> 16) & 0xFF));
            if (paddingIndex == 3) {
                bytes.AppendCharacter(static_cast<char>((block >> 8) & 0xFF));
            }
            usedCount = 0;
            break;
        }
        const uint32_t block = (static_cast<uint32_t>(digits[0]) << 18)
            | (static_cast<uint32_t>(digits[1]) << 12)
            | (static_cast<uint32_t>(digits[2]) << 6)
            | static_cast<uint32_t>(digits[3]);
        bytes.AppendCharacter(static_cast<char>((block >> 16) & 0xFF));
        bytes.AppendCharacter(static_cast<char>((block >> 8) & 0xFF));
        bytes.AppendCharacter(static_cast<char>(block & 0xFF));
        usedCount = 0;
    }
    if (usedCount != 0) {
        bytes.Clear();
        return false;
    }
    return true;
}

}  // namespace HarmonyMcp
