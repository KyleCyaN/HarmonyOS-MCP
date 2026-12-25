#include "Core/Image.h"

#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

namespace HarmonyMcp {
namespace {

template <typename Interface>
class ComPointer {
public:
    ComPointer() noexcept = default;
    ComPointer(const ComPointer&) = delete;
    ComPointer& operator=(const ComPointer&) = delete;

    ~ComPointer() {
        if (pointer != nullptr) {
            pointer->Release();
        }
    }

    Interface* Get() const noexcept {
        return pointer;
    }

    Interface* operator->() const noexcept {
        return pointer;
    }

    Interface** Receive() noexcept {
        if (pointer != nullptr) {
            pointer->Release();
            pointer = nullptr;
        }
        return &pointer;
    }

private:
    Interface* pointer = nullptr;
};

class ComSession {
public:
    ComSession() noexcept : status(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {
    }

    ComSession(const ComSession&) = delete;
    ComSession& operator=(const ComSession&) = delete;

    ~ComSession() {
        if (SUCCEEDED(status)) {
            CoUninitialize();
        }
    }

    bool IsReady() const noexcept {
        return SUCCEEDED(status) || status == RPC_E_CHANGED_MODE;
    }

private:
    HRESULT status = E_FAIL;
};

bool Report(const char* step, HRESULT status, String& problem) {
    problem = String::Format("The image could not be %s (error 0x%08lX).", step, static_cast<unsigned long>(status));
    return false;
}

}  // namespace

bool ConvertImage(const String& bytes, const ImageRequest& request, ImageResult& result, String& problem) {
    result = ImageResult();
    problem.Clear();
    const size_t byteCount = bytes.Length();
    if (byteCount == 0) {
        problem = String("The image is empty.");
        return false;
    }
    if (byteCount > 0x7FFFFFFF) {
        problem = String("The image is too large.");
        return false;
    }

    ComSession session;
    if (!session.IsReady()) {
        Report("opened", E_FAIL, problem);
        result = ImageResult();
        return false;
    }

    ComPointer<IWICImagingFactory> factory;
    HRESULT status = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.Receive()));
    if (FAILED(status)) {
        Report("opened", status, problem);
        result = ImageResult();
        return false;
    }

    ComPointer<IWICStream> inputStream;
    ComPointer<IWICBitmapDecoder> decoder;
    ComPointer<IWICBitmapFrameDecode> frame;
    status = factory->CreateStream(inputStream.Receive());
    if (FAILED(status)) {
        Report("read", status, problem);
        result = ImageResult();
        return false;
    }
    status = inputStream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(bytes.Data())),
        static_cast<DWORD>(bytes.Length()));
    if (FAILED(status)) {
        Report("read", status, problem);
        result = ImageResult();
        return false;
    }
    status = factory->CreateDecoderFromStream(inputStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.Receive());
    if (FAILED(status)) {
        Report("read", status, problem);
        result = ImageResult();
        return false;
    }
    status = decoder->GetFrame(0, frame.Receive());
    if (FAILED(status)) {
        Report("read", status, problem);
        result = ImageResult();
        return false;
    }
    UINT sourceWidth = 0;
    UINT sourceHeight = 0;
    status = frame->GetSize(&sourceWidth, &sourceHeight);
    if (FAILED(status)) {
        Report("read", status, problem);
        result = ImageResult();
        return false;
    }
    if (sourceWidth == 0 || sourceHeight == 0 || sourceWidth > 100000 || sourceHeight > 100000) {
        Report("read", E_FAIL, problem);
        result = ImageResult();
        return false;
    }

    // Cut out the requested part; anything outside of the image is dropped.
    int64_t left = 0;
    int64_t top = 0;
    int64_t right = static_cast<int64_t>(sourceWidth);
    int64_t bottom = static_cast<int64_t>(sourceHeight);
    const ImageArea& area = request.area;
    if (!(area.width == 0 && area.height == 0)) {
        left = area.left > 0 ? static_cast<int64_t>(area.left) : 0;
        top = area.top > 0 ? static_cast<int64_t>(area.top) : 0;
        const int64_t areaRight = static_cast<int64_t>(area.left) + static_cast<int64_t>(area.width);
        const int64_t areaBottom = static_cast<int64_t>(area.top) + static_cast<int64_t>(area.height);
        if (areaRight < right) {
            right = areaRight;
        }
        if (areaBottom < bottom) {
            bottom = areaBottom;
        }
        if (right <= left || bottom <= top) {
            problem = String("The area is outside of the image.");
            result = ImageResult();
            return false;
        }
    }
    const ImageArea shownArea = {
        static_cast<int32_t>(left),
        static_cast<int32_t>(top),
        static_cast<int32_t>(right - left),
        static_cast<int32_t>(bottom - top),
    };

    // Scale the longer side down when requested; never scale up.
    uint64_t width = static_cast<uint64_t>(shownArea.width);
    uint64_t height = static_cast<uint64_t>(shownArea.height);
    if (request.longestSide > 0) {
        const uint64_t limit = static_cast<uint64_t>(request.longestSide);
        if (width >= height && width > limit) {
            height = (height * limit + width / 2) / width;
            if (height == 0) {
                height = 1;
            }
            width = limit;
        } else if (height > width && height > limit) {
            width = (width * limit + height / 2) / height;
            if (width == 0) {
                width = 1;
            }
            height = limit;
        }
    }

    ComPointer<IWICBitmapClipper> clipper;
    ComPointer<IWICBitmapScaler> scaler;
    ComPointer<IWICFormatConverter> converter;
    status = factory->CreateBitmapClipper(clipper.Receive());
    if (FAILED(status)) {
        Report("converted", status, problem);
        result = ImageResult();
        return false;
    }
    WICRect rectangle = {};
    rectangle.X = shownArea.left;
    rectangle.Y = shownArea.top;
    rectangle.Width = shownArea.width;
    rectangle.Height = shownArea.height;
    status = clipper->Initialize(frame.Get(), &rectangle);
    if (FAILED(status)) {
        Report("converted", status, problem);
        result = ImageResult();
        return false;
    }
    status = factory->CreateBitmapScaler(scaler.Receive());
    if (FAILED(status)) {
        Report("converted", status, problem);
        result = ImageResult();
        return false;
    }
    status = scaler->Initialize(clipper.Get(), static_cast<UINT>(width), static_cast<UINT>(height), WICBitmapInterpolationModeFant);
    if (FAILED(status)) {
        Report("converted", status, problem);
        result = ImageResult();
        return false;
    }
    status = factory->CreateFormatConverter(converter.Receive());
    if (FAILED(status)) {
        Report("converted", status, problem);
        result = ImageResult();
        return false;
    }
    status = converter->Initialize(scaler.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0.0,
        WICBitmapPaletteTypeCustom);
    if (FAILED(status)) {
        Report("converted", status, problem);
        result = ImageResult();
        return false;
    }

    ComPointer<IStream> outputStream;
    ComPointer<IWICBitmapEncoder> encoder;
    ComPointer<IWICBitmapFrameEncode> outputFrame;
    ComPointer<IPropertyBag2> properties;
    status = CreateStreamOnHGlobal(nullptr, TRUE, outputStream.Receive());
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    status = factory->CreateEncoder(request.format == ImageFormat::Png ? GUID_ContainerFormatPng : GUID_ContainerFormatJpeg,
        nullptr, encoder.Receive());
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    status = encoder->Initialize(outputStream.Get(), WICBitmapEncoderNoCache);
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    status = encoder->CreateNewFrame(outputFrame.Receive(), properties.Receive());
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    if (request.format == ImageFormat::Jpeg) {
        uint32_t quality = request.quality;
        if (quality < 1) {
            quality = 1;
        }
        if (quality > 100) {
            quality = 100;
        }
        wchar_t optionName[] = L"ImageQuality";
        PROPBAG2 option = {};
        option.pstrName = optionName;
        VARIANT optionValue = {};
        optionValue.vt = VT_R4;
        optionValue.fltVal = static_cast<float>(quality) / 100.0f;
        status = properties->Write(1, &option, &optionValue);
        if (FAILED(status)) {
            Report("written", status, problem);
            result = ImageResult();
            return false;
        }
    }
    status = outputFrame->Initialize(properties.Get());
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    status = outputFrame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height));
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat24bppBGR;
    status = outputFrame->SetPixelFormat(&pixelFormat);
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    status = outputFrame->WriteSource(converter.Get(), nullptr);
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    status = outputFrame->Commit();
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    status = encoder->Commit();
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }

    STATSTG statistics = {};
    status = outputStream->Stat(&statistics, STATFLAG_NONAME);
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    LARGE_INTEGER start = {};
    status = outputStream->Seek(start, STREAM_SEEK_SET, nullptr);
    if (FAILED(status)) {
        Report("written", status, problem);
        result = ImageResult();
        return false;
    }
    const uint64_t totalBytes = static_cast<uint64_t>(statistics.cbSize.QuadPart);
    uint64_t remaining = totalBytes;
    char buffer[16384];
    while (remaining > 0) {
        const ULONG requestSize = static_cast<ULONG>(remaining < sizeof(buffer) ? remaining : sizeof(buffer));
        ULONG readCount = 0;
        status = outputStream->Read(buffer, requestSize, &readCount);
        if (FAILED(status) || readCount == 0) {
            Report("written", FAILED(status) ? status : E_FAIL, problem);
            result = ImageResult();
            return false;
        }
        result.bytes.Append(buffer, static_cast<size_t>(readCount));
        remaining -= static_cast<uint64_t>(readCount);
    }

    result.sourceWidth = static_cast<uint32_t>(sourceWidth);
    result.sourceHeight = static_cast<uint32_t>(sourceHeight);
    result.area = shownArea;
    result.width = static_cast<uint32_t>(width);
    result.height = static_cast<uint32_t>(height);
    return true;
}

const char* ImageMimeType(ImageFormat format) noexcept {
    return format == ImageFormat::Png ? "image/png" : "image/jpeg";
}

}  // namespace HarmonyMcp
