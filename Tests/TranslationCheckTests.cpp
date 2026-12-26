#include "TestFramework.h"

#include "Adapters/TranslationCheck.h"

#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

TEST_CASE(TranslationLanguages) {
    CHECK_TEXT(LanguageOf(String("zh_CN")).Data(), "zh_CN");
    CHECK_TEXT(LanguageOf(String("ar")).Data(), "ar");
    CHECK_TEXT(LanguageOf(String("en_US-dark")).Data(), "en_US");
    CHECK_TEXT(LanguageOf(String("mcc460-zh_CN")).Data(), "zh_CN");
    CHECK_TEXT(LanguageOf(String("base")).Data(), "");
    CHECK_TEXT(LanguageOf(String("dark")).Data(), "");
    CHECK_TEXT(LanguageOf(String("rawfile")).Data(), "");
    CHECK_TEXT(LanguageOf(String("tv")).Data(), "");
    CHECK_TEXT(LanguageOf(String("zh_Hant_TW")).Data(), "zh_Hant_TW");
    CHECK_TEXT(LanguageOf(String("phone")).Data(), "");
    CHECK_TEXT(LanguageOf(String("en_XX1")).Data(), "");
    CHECK_TEXT(LanguageOf(String("zh_CN_x")).Data(), "");
}

TEST_CASE(TranslationPlaceholders) {
    const Array<String> placeholders = FindPlaceholders(String("%1$s has %d of 5%% and %.2f"));
    CHECK_INTEGER(placeholders.Count(), 3);
    const Array<String> none = FindPlaceholders(String("100% done"));
    CHECK_INTEGER(none.Count(), 0);
}

TEST_CASE(TranslationHardcoded) {
    const String source(
        "Text('Hello')\n"
        "Text($r('app.string.a'))\n"
        "console.info('\xE4\xB8\xAD\xE6\x96\x87')\n"
        "// Text('no')\n"
        "let a = '\xE4\xBD\xA0\xE5\xA5\xBD';\n"
        "Button(\"OK\")\n"
        "Text(`${count}`)\n");
    const Array<SourceFinding> findings = FindHardcodedTexts(source);
    REQUIRE(findings.Count() == 3);
    CHECK_INTEGER(findings[0].line, 1);
    CHECK_TEXT(findings[0].text.Data(), "Hello");
    CHECK_INTEGER(findings[1].line, 5);
    CHECK_TEXT(findings[1].text.Data(), "\xE4\xBD\xA0\xE5\xA5\xBD");
    CHECK_INTEGER(findings[2].line, 6);
    CHECK_TEXT(findings[2].text.Data(), "OK");
}

TEST_CASE(TranslationResourceArgumentsAreVisible) {
    const String source(
        "Text($r('app.string.message', 'Welcome', '\xE4\xB8\xAD'))\n"
        "Button($r('app.string.action', $r('app.string.other', 'Next'), 'Cancel'))\n"
        "console.info($r('app.string.debug', '\xE4\xB8\xAD'))\n"
        "Text($r(/* key */ 'app.string.title'))\n");
    const Array<SourceFinding> findings = FindHardcodedTexts(source);
    REQUIRE(findings.Count() == 4);
    CHECK_TEXT(findings[0].text.Data(), "Welcome");
    CHECK_TEXT(findings[1].text.Data(), "\xE4\xB8\xAD");
    CHECK_TEXT(findings[2].text.Data(), "Next");
    CHECK_TEXT(findings[3].text.Data(), "Cancel");
    CHECK_INTEGER(findings[3].line, 2);
}

TEST_CASE(TranslationNestedResourceValuesKeepTextContext) {
    const Array<SourceFinding> found = FindHardcodedTexts(
        "Text($r('app.string.title', format(upper('Welcome')), $r('app.string.label', wrap('Next'))))\n"
        "Text($r('app.string.title', $rawfile('image.png')))\n"
        "console.info(format($r('app.string.log', wrap('Debug'))))\n");
    REQUIRE(found.Count() == 2);
    CHECK_TEXT(found[0].text.Data(), "Welcome");
    CHECK_TEXT(found[1].text.Data(), "Next");
}

TEST_CASE(TranslationFixedSides) {
    const String source(
        "Text('a').margin({ left: 5, right: 2 }).padding({ top: 1 })\n"
        "// .margin({ left: 1 })\n"
        "Row().padding({ start: 2 }).padding({\n"
        " right: 3 })\n");
    const Array<SourceFinding> findings = FindFixedSides(source);
    REQUIRE(findings.Count() == 2);
    CHECK_INTEGER(findings[0].line, 1);
    CHECK_TEXT(findings[0].text.Data(), "margin left, right");
    CHECK_INTEGER(findings[1].line, 4);
    CHECK_TEXT(findings[1].text.Data(), "padding right");
}

TEST_CASE(TranslationUnclosedText) {
    const String source(
        "let a = 'abc\n"
        "Text('Hi')\n");
    const Array<SourceFinding> findings = FindHardcodedTexts(source);
    REQUIRE(findings.Count() == 1);
    CHECK_INTEGER(findings[0].line, 2);
    CHECK_TEXT(findings[0].text.Data(), "Hi");
}

}  // namespace HarmonyMcp
