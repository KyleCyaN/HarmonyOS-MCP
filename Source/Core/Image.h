#pragma once

#include <stdint.h>

#include "Core/String.h"

namespace HarmonyMcp {

enum class ImageFormat { Jpeg, Png };

struct ImageArea {
    int32_t left = 0;
    int32_t top = 0;
    int32_t width = 0;                  // 0 together with height 0: the whole image
    int32_t height = 0;
};

struct ImageRequest {
    ImageArea area;                     // cut out before scaling; parts outside of the image are dropped
    uint32_t longestSide = 0;           // the result is scaled down to this size; 0: no scaling; never scaled up
    ImageFormat format = ImageFormat::Jpeg;
    uint32_t quality = 80;              // 1..100, only for JPEG
};

struct ImageResult {
    String bytes;                       // the encoded file
    uint32_t sourceWidth = 0;
    uint32_t sourceHeight = 0;
    ImageArea area;                     // the part of the source that is shown
    uint32_t width = 0;
    uint32_t height = 0;
};

// bytes is a JPEG or PNG file. On failure problem is a text for the user.
bool ConvertImage(const String& bytes, const ImageRequest& request, ImageResult& result, String& problem);
const char* ImageMimeType(ImageFormat format) noexcept;         // "image/jpeg" or "image/png"

}  // namespace HarmonyMcp
