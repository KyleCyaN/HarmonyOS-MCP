#include "TestFramework.h"

#include "../Source/Core/WideString.h"

namespace HarmonyMcp {

TEST_CASE(WideStringRoundTripsChinese) {
    const char* chineseText = "\xE9\xB8\xBF\xE8\x92\x99NEXT";
    WideString chinese(chineseText);
    CHECK_INTEGER(chinese.Length(), 6);
    CHECK_TEXT(chinese.ToUtf8().Data(), chineseText);

    const char* emojiText = "\xF0\x9F\x98\x80";
    WideString emoji(emojiText);
    CHECK_INTEGER(emoji.Length(), 2);
    CHECK_TEXT(emoji.ToUtf8().Data(), emojiText);

    const char* combinedText = "\xE9\xB8\xBF\xE8\x92\x99NEXT\xF0\x9F\x98\x80";
    WideString combined(combinedText);
    CHECK_INTEGER(combined.Length(), 8);
    CHECK_TEXT(combined.ToUtf8().Data(), combinedText);
}

TEST_CASE(WideStringEmpty) {
    WideString empty;
    CHECK(empty.IsEmpty());
    CHECK_INTEGER(empty.Length(), 0);
    CHECK_TEXT(empty.ToUtf8().Data(), "");
    CHECK(empty.Data() != nullptr);
    CHECK(empty.Data()[0] == L'\0');

    WideString fromString(String(""));
    CHECK(fromString.IsEmpty());
    CHECK_INTEGER(fromString.Length(), 0);
}

TEST_CASE(Utf8ValidationCases) {
    CHECK(IsValidUtf8(String("abc")));
    CHECK(IsValidUtf8(String("")));
    CHECK(IsValidUtf8(String("\xE9\xB8\xBF\xE8\x92\x99NEXT")));
    CHECK(IsValidUtf8(String("\xF0\x9F\x98\x80")));

    CHECK(!IsValidUtf8(String("\xC0\x80")));
    CHECK(!IsValidUtf8(String("\xED\xA0\x80")));
    CHECK(!IsValidUtf8(String("\xF4\x90\x80\x80")));
    CHECK(!IsValidUtf8(String("\xE9\xB8")));
    CHECK(!IsValidUtf8(String("\xFF")));
}

TEST_CASE(DecodeConsoleTextKeepsUtf8) {
    String utf8Text("\xE9\xB8\xBF\xE8\x92\x99");
    String decoded = DecodeConsoleText(utf8Text);
    CHECK(decoded == utf8Text);
    CHECK_TEXT(decoded.Data(), "\xE9\xB8\xBF\xE8\x92\x99");

    CHECK(DecodeConsoleText(String("")).IsEmpty());
}

TEST_CASE(WideStringAppendSelf) {
    WideString text(L"0123456789abcde", 15);
    text.Append(text.Data(), text.Length());
    CHECK_INTEGER(text.Length(), 30);
    CHECK_TEXT(text.ToUtf8().Data(), "0123456789abcde0123456789abcde");
}

}  // namespace HarmonyMcp
