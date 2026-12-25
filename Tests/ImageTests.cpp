#include "TestFramework.h"

#include "Core/Base64.h"
#include "Core/Image.h"

namespace HarmonyMcp {
namespace {

String SampleImage() {
    String bytes;
    DecodeBase64(String("iVBORw0KGgoAAAANSUhEUgAAACgAAAAUCAIAAABwJOjsAAAAJ0lEQVR42mP4z8BANqJA63+GUYtHLR61eNTiUYtHLR61eNTikWMxAGDtHQ7V1k7XAAAAAElFTkSuQmCC"), bytes);
    return bytes;
}

}  // namespace

TEST_CASE(ImageWhole) {
    const String image = SampleImage();
    REQUIRE(!image.IsEmpty());
    ImageRequest request;
    ImageResult result;
    String problem;
    REQUIRE(ConvertImage(image, request, result, problem));
    CHECK_INTEGER(result.sourceWidth, 40);
    CHECK_INTEGER(result.sourceHeight, 20);
    CHECK_INTEGER(result.width, 40);
    CHECK_INTEGER(result.height, 20);
    CHECK_INTEGER(result.area.width, 40);
    REQUIRE(result.bytes.Length() >= 2);
    CHECK_INTEGER(static_cast<unsigned char>(result.bytes[0]), 0xFF);
    CHECK_INTEGER(static_cast<unsigned char>(result.bytes[1]), 0xD8);
}

TEST_CASE(ImageScaled) {
    const String image = SampleImage();
    ImageRequest request;
    request.longestSide = 10;
    request.format = ImageFormat::Png;
    ImageResult result;
    String problem;
    REQUIRE(ConvertImage(image, request, result, problem));
    REQUIRE(result.bytes.Length() >= 4);
    CHECK_INTEGER(result.width, 10);
    CHECK_INTEGER(result.height, 5);
    CHECK_INTEGER(static_cast<unsigned char>(result.bytes[0]), 0x89);
    CHECK(result.bytes[1] == 'P');
    CHECK(result.bytes[2] == 'N');
    CHECK(result.bytes[3] == 'G');

    ImageResult again;
    REQUIRE(ConvertImage(result.bytes, request, again, problem));
    CHECK_INTEGER(again.sourceWidth, 10);
    CHECK_INTEGER(again.sourceHeight, 5);

    request.longestSide = 100;
    ImageResult large;
    REQUIRE(ConvertImage(image, request, large, problem));
    CHECK_INTEGER(large.width, 40);
    CHECK_INTEGER(large.height, 20);
}

TEST_CASE(ImageArea) {
    const String image = SampleImage();
    ImageRequest request;
    request.area.left = 30;
    request.area.top = 10;
    request.area.width = 100;
    request.area.height = 100;
    ImageResult result;
    String problem;
    REQUIRE(ConvertImage(image, request, result, problem));
    CHECK_INTEGER(result.area.left, 30);
    CHECK_INTEGER(result.area.top, 10);
    CHECK_INTEGER(result.area.width, 10);
    CHECK_INTEGER(result.area.height, 10);
    CHECK_INTEGER(result.width, 10);
    CHECK_INTEGER(result.height, 10);

    ImageRequest outsideRequest;
    outsideRequest.area.left = 50;
    outsideRequest.area.top = 0;
    outsideRequest.area.width = 5;
    outsideRequest.area.height = 5;
    ImageResult outsideResult;
    CHECK(!ConvertImage(image, outsideRequest, outsideResult, problem));
    CHECK_TEXT(problem.Data(), "The area is outside of the image.");

    ImageRequest negativeRequest;
    negativeRequest.area.left = -5;
    negativeRequest.area.top = -5;
    negativeRequest.area.width = 10;
    negativeRequest.area.height = 10;
    ImageResult negativeResult;
    REQUIRE(ConvertImage(image, negativeRequest, negativeResult, problem));
    CHECK_INTEGER(negativeResult.area.left, 0);
    CHECK_INTEGER(negativeResult.area.top, 0);
    CHECK_INTEGER(negativeResult.area.width, 5);
    CHECK_INTEGER(negativeResult.area.height, 5);
}

TEST_CASE(ImageBroken) {
    ImageRequest request;
    ImageResult result;
    String problem;
    CHECK(!ConvertImage(String("not an image"), request, result, problem));
    CHECK(problem.StartsWith(String("The image could not be read")));

    CHECK(!ConvertImage(String(""), request, result, problem));
    CHECK_TEXT(problem.Data(), "The image is empty.");
}

TEST_CASE(ImageTypes) {
    CHECK_TEXT(ImageMimeType(ImageFormat::Jpeg), "image/jpeg");
    CHECK_TEXT(ImageMimeType(ImageFormat::Png), "image/png");
}

}  // namespace HarmonyMcp
