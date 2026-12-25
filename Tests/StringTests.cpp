#include "TestFramework.h"

#include "../Source/Core/String.h"

namespace HarmonyMcp {

TEST_CASE(StringDefaultIsEmptyText) {
    String text;
    CHECK(text.IsEmpty());
    CHECK_INTEGER(text.Length(), 0);
    CHECK_TEXT(text.Data(), "");
    CHECK(text.Data() != nullptr);
    CHECK(text == String(""));
    CHECK(text != String("a"));
}

TEST_CASE(StringAppendSelf) {
    String text("abc");
    text.Append(text);
    CHECK_TEXT(text.Data(), "abcabc");
    CHECK_INTEGER(text.Length(), 6);

    for (int i = 0; i < 5; ++i) {
        text.Append(text);
    }
    CHECK_INTEGER(text.Length(), 192);

    String partial("0123456789abcde");
    partial.Append(partial.Data() + 10, 5);
    CHECK_TEXT(partial.Data(), "0123456789abcdeabcde");
}

TEST_CASE(StringFormatWorks) {
    String formatted = String::Format("%s-%d", "a", 7);
    CHECK_TEXT(formatted.Data(), "a-7");

    String pattern;
    for (int i = 0; i < 5000; ++i) {
        pattern.AppendCharacter('x');
    }
    String padded = String::Format("%s", pattern.Data());
    CHECK_INTEGER(padded.Length(), 5000);
    CHECK_TEXT(padded.Data(), pattern.Data());

    CHECK_TEXT(String::Format("%s", "").Data(), "");
}

TEST_CASE(StringIndexOfCases) {
    String haystack("banana");
    CHECK_INTEGER(haystack.IndexOf("an"), 1);
    CHECK_INTEGER(haystack.IndexOf("na"), 2);
    CHECK_INTEGER(haystack.IndexOf("an", 2), 3);
    CHECK_INTEGER(haystack.IndexOf(String()), 0);
    CHECK_INTEGER(haystack.IndexOf(String(), 3), 3);
    CHECK_INTEGER(haystack.IndexOf(String(), 7), String::notFound);
    CHECK_INTEGER(haystack.IndexOf("z", 0), String::notFound);
    CHECK_INTEGER(haystack.IndexOf("banana"), 0);
    CHECK_INTEGER(haystack.LastIndexOf('a'), 5);
    CHECK_INTEGER(haystack.LastIndexOf('z'), String::notFound);
    CHECK(haystack.Contains("ana"));
    CHECK(!haystack.Contains(String("xyz")));
}

TEST_CASE(StringSubstringClamps) {
    String text("hello");
    CHECK_TEXT(text.Substring(1, 3).Data(), "ell");
    CHECK_TEXT(text.Substring(9).Data(), "");
    CHECK_TEXT(text.Substring(3, 100).Data(), "lo");
    CHECK_TEXT(text.Substring(0).Data(), "hello");
    CHECK_TEXT(text.Substring(5).Data(), "");
}

TEST_CASE(StringTrimCases) {
    CHECK_TEXT(String("  hi \t").Trim().Data(), "hi");
    CHECK_TEXT(String("\r\n hello \r\n").Trim().Data(), "hello");
    CHECK_TEXT(String("   ").Trim().Data(), "");
    CHECK_TEXT(String("").Trim().Data(), "");
    CHECK_TEXT(String("a b").Trim().Data(), "a b");
}

TEST_CASE(StringReplaceAll) {
    String replaced = String("aXbXc").Replace("X", "--");
    CHECK_TEXT(replaced.Data(), "a--b--c");
    CHECK_TEXT(String("abc").Replace(String(), "-").Data(), "abc");
    CHECK_TEXT(String("no match").Replace("z", "y").Data(), "no match");
    CHECK_TEXT(String("aaa").Replace("a", "").Data(), "");
}

TEST_CASE(StringSplitCases) {
    Array<String> parts = String("a,,b").Split(',');
    CHECK_INTEGER(parts.Count(), 3);
    CHECK_TEXT(parts[0].Data(), "a");
    CHECK_TEXT(parts[1].Data(), "");
    CHECK_TEXT(parts[2].Data(), "b");

    Array<String> empty = String("").Split(',');
    CHECK_INTEGER(empty.Count(), 1);
    CHECK_TEXT(empty[0].Data(), "");

    Array<String> none = String("abc").Split(',');
    CHECK_INTEGER(none.Count(), 1);
    CHECK_TEXT(none[0].Data(), "abc");
}

TEST_CASE(StringSplitLinesCases) {
    Array<String> windowsLines = String("a\r\nb\n").SplitLines();
    CHECK_INTEGER(windowsLines.Count(), 2);
    CHECK_TEXT(windowsLines[0].Data(), "a");
    CHECK_TEXT(windowsLines[1].Data(), "b");

    Array<String> blankLine = String("a\n\nb").SplitLines();
    CHECK_INTEGER(blankLine.Count(), 3);
    CHECK_TEXT(blankLine[0].Data(), "a");
    CHECK_TEXT(blankLine[1].Data(), "");
    CHECK_TEXT(blankLine[2].Data(), "b");

    CHECK_INTEGER(String("").SplitLines().Count(), 0);
    CHECK_INTEGER(String("a").SplitLines().Count(), 1);
    CHECK_INTEGER(String("\n").SplitLines().Count(), 1);
    CHECK_INTEGER(String("a\n\n").SplitLines().Count(), 2);
}

TEST_CASE(StringParseIntegerLimits) {
    int64_t value = 0;

    CHECK(String("9223372036854775807").ParseInteger(value));
    CHECK(value == INT64_MAX);
    CHECK(String("-9223372036854775808").ParseInteger(value));
    CHECK(value == INT64_MIN);
    CHECK(String("0").ParseInteger(value));
    CHECK_INTEGER(value, 0);
    CHECK(String("-1").ParseInteger(value));
    CHECK_INTEGER(value, -1);

    CHECK(!String("9223372036854775808").ParseInteger(value));
    CHECK(!String("-9223372036854775809").ParseInteger(value));
    CHECK(!String("").ParseInteger(value));
    CHECK(!String("-").ParseInteger(value));
    CHECK(!String("+1").ParseInteger(value));
    CHECK(!String(" 1").ParseInteger(value));
    CHECK(!String("1a").ParseInteger(value));
    CHECK(!String("1 ").ParseInteger(value));
}

TEST_CASE(StringEmbeddedNul) {
    String text("a\0b", 3);
    CHECK_INTEGER(text.Length(), 3);
    CHECK(text != String("a"));
    CHECK_INTEGER(text.Length(), 3);
    CHECK(text.Data()[0] == 'a');
    CHECK(text.Data()[2] == 'b');
    CHECK(text.Data()[3] == '\0');
    CHECK(text.Equals("a\0b", 3));
    CHECK(!text.Equals("a", 1));
}

TEST_CASE(StringEqualsIgnoreCaseAscii) {
    CHECK(String("Hello").EqualsIgnoreCase("hELLo"));
    CHECK(!String("Hello").EqualsIgnoreCase("Hell"));
    CHECK(String("").EqualsIgnoreCase(String()));
    CHECK(!String("a").EqualsIgnoreCase(String("b")));
}

TEST_CASE(StringStartsEndsWith) {
    String text("filename.txt");
    CHECK(text.StartsWith("file"));
    CHECK(!text.StartsWith("name"));
    CHECK(text.EndsWith(".txt"));
    CHECK(!text.EndsWith(".tx"));
    CHECK(text.StartsWith(String()));
    CHECK(text.EndsWith(String()));
    CHECK(!String("ab").StartsWith("abc"));
}

}  // namespace HarmonyMcp
