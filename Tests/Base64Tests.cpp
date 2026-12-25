#include "TestFramework.h"

#include "Core/Base64.h"

namespace HarmonyMcp {

TEST_CASE(Base64Encode) {
    CHECK_TEXT(EncodeBase64(String("")).Data(), "");
    CHECK_TEXT(EncodeBase64(String("f")).Data(), "Zg==");
    CHECK_TEXT(EncodeBase64(String("fo")).Data(), "Zm8=");
    CHECK_TEXT(EncodeBase64(String("foo")).Data(), "Zm9v");
    CHECK_TEXT(EncodeBase64(String("foobar")).Data(), "Zm9vYmFy");
}

TEST_CASE(Base64Decode) {
    String bytes;
    REQUIRE(DecodeBase64(String(""), bytes));
    CHECK_INTEGER(bytes.Length(), 0);

    REQUIRE(DecodeBase64(String("Zg=="), bytes));
    CHECK_TEXT(bytes.Data(), "f");
    CHECK_INTEGER(bytes.Length(), 1);

    REQUIRE(DecodeBase64(String("Zm8="), bytes));
    CHECK_TEXT(bytes.Data(), "fo");
    CHECK_INTEGER(bytes.Length(), 2);

    REQUIRE(DecodeBase64(String("Zm9v"), bytes));
    CHECK_TEXT(bytes.Data(), "foo");
    CHECK_INTEGER(bytes.Length(), 3);

    REQUIRE(DecodeBase64(String("Zm9vYmFy"), bytes));
    CHECK_TEXT(bytes.Data(), "foobar");
    CHECK_INTEGER(bytes.Length(), 6);

    REQUIRE(DecodeBase64(String(" Zm9v\r\nYmFy "), bytes));
    CHECK_TEXT(bytes.Data(), "foobar");
    CHECK_INTEGER(bytes.Length(), 6);

    const String binary("\0\xFF", 2);
    const String encoded = EncodeBase64(binary);
    CHECK_TEXT(encoded.Data(), "AP8=");
    CHECK_INTEGER(encoded.Length(), 4);
    REQUIRE(DecodeBase64(encoded, bytes));
    CHECK_INTEGER(bytes.Length(), 2);
    CHECK(bytes[0] == '\0');
    CHECK_INTEGER(static_cast<unsigned char>(bytes[1]), 0xFF);
}

TEST_CASE(Base64Invalid) {
    String bytes;
    CHECK(!DecodeBase64(String("Zg"), bytes));
    CHECK_INTEGER(bytes.Length(), 0);
    CHECK(!DecodeBase64(String("Zg="), bytes));
    CHECK_INTEGER(bytes.Length(), 0);
    CHECK(!DecodeBase64(String("Z==="), bytes));
    CHECK_INTEGER(bytes.Length(), 0);
    CHECK(!DecodeBase64(String("Zg==Zg=="), bytes));
    CHECK_INTEGER(bytes.Length(), 0);
    CHECK(!DecodeBase64(String("Zm9*"), bytes));
    CHECK_INTEGER(bytes.Length(), 0);
}

}  // namespace HarmonyMcp
