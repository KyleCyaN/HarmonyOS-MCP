#include "Adapters/EmulatorGraphics.h"

#include "Core/Thread.h"

#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <roapi.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "runtimeobject.lib")

namespace HarmonyMcp {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
using namespace ABI::Windows::Graphics;
using namespace ABI::Windows::Graphics::Capture;
using namespace ABI::Windows::Graphics::DirectX;
using namespace ABI::Windows::Graphics::DirectX::Direct3D11;
using Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;

namespace {

struct Runtime {
    HRESULT status = RoInitialize(RO_INIT_MULTITHREADED);
    ~Runtime() {
        if (SUCCEEDED(status)) {
            RoUninitialize();
        }
    }
};

template<class T>
void CloseObject(ComPtr<T>& object) {
    ComPtr<ABI::Windows::Foundation::IClosable> closable;
    if (object && SUCCEEDED(object.As(&closable))) {
        closable->Close();
    }
    object.Reset();
}

int64_t Timestamp() {
    LARGE_INTEGER tick = {}, frequency = {};
    QueryPerformanceCounter(&tick);
    QueryPerformanceFrequency(&frequency);
    return (tick.QuadPart / frequency.QuadPart) * 10000000 +
           (tick.QuadPart % frequency.QuadPart) * 10000000 / frequency.QuadPart;
}

}  // namespace

class EmulatorGraphics::State {
public:
    State(HWND target, DWORD pid, int width, int height) : owner(pid), window(target), size{width, height} {}
    ~State() {
        prepare.Join();
        CloseObject(session);
        CloseObject(pool);
    }

    // Do not crop a larger surface or guess at borders. The DWM rectangle
    // must coincide exactly with the already verified physical client area.
    bool ExactClient() const {
        DWORD pid = 0;
        POINT origin = {};
        RECT bounds = {};
        return GetWindowThreadProcessId(window, &pid) && owner && pid == owner &&
               IsWindowVisible(window) && !IsIconic(window) && !GetWindow(window, GW_OWNER) &&
               ClientToScreen(window, &origin) &&
               SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) &&
               bounds.left == origin.x && bounds.top == origin.y &&
               bounds.right - bounds.left == size.Width && bounds.bottom - bounds.top == size.Height;
    }

    // The WinRT factory and D3D device can take hundreds of milliseconds.
    // Keep sampling via PrintWindow until the free-threaded pool is ready.
    bool Begin() {
        return SUCCEEDED(runtime.status) && prepare.Start(Prepare, this);
    }

    static void Prepare(void* contextData) {
        State& self = *static_cast<State*>(contextData);
        Runtime apartment;
        if (SUCCEEDED(apartment.status) &&
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            self.initialized = self.Start();
        }
    }

    HRESULT Start() {
        if (FAILED(runtime.status) || !ExactClient()) {
            return S_FALSE;
        }
        ComPtr<IGraphicsCaptureItemInterop> factory;
        HRESULT hr = RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem).Get(),
                                            IID_PPV_ARGS(&factory));
        if (FAILED(hr)) {
            return hr;
        }
        ComPtr<IGraphicsCaptureItem> item;
        hr = factory->CreateForWindow(window, IID_PPV_ARGS(&item));
        if (FAILED(hr)) {
            return hr;
        }
        SizeInt32 actual = {};
        if (FAILED(item->get_Size(&actual)) || actual.Width != size.Width || actual.Height != size.Height) {
            return S_FALSE;
        }
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IInspectable> inspectable;
        ComPtr<IDirect3DDevice> wrapper;
        ComPtr<IDirect3D11CaptureFramePoolStatics2> pools;
        if (FAILED(hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)) ||
            FAILED(hr = device.As(&dxgi)) ||
            FAILED(hr = CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), &inspectable)) ||
            FAILED(hr = inspectable.As(&wrapper)) ||
            FAILED(hr = RoGetActivationFactory(
                HStringReference(RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool).Get(), IID_PPV_ARGS(&pools))) ||
            FAILED(hr = pools->CreateFreeThreaded(wrapper.Get(), DirectXPixelFormat_B8G8R8A8UIntNormalized, 2, size, &pool)) ||
            FAILED(hr = pool->CreateCaptureSession(item.Get(), &session))) {
            return hr;
        }
        ComPtr<IGraphicsCaptureSession2> cursor;
        if (FAILED(hr = session.As(&cursor)) || FAILED(hr = cursor->put_IsCursorCaptureEnabled(false))) {
            return hr;
        }

        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = size.Width;
        desc.Height = size.Height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hr = device->CreateTexture2D(&desc, nullptr, &staging);
        if (FAILED(hr) || !ExactClient()) {
            return FAILED(hr) ? hr : E_ACCESSDENIED;
        }
        return session->StartCapture();
    }

    GraphicsResult Read(void* pixels) {
        if (!prepare.Wait(0)) {
            return GraphicsResult::Idle;
        }
        prepare.Join();
        if (initialized == E_ACCESSDENIED) {
            return GraphicsResult::Rejected;
        }
        if (initialized != S_OK) {
            return GraphicsResult::Idle;
        }
        if (!ExactClient()) {
            return GraphicsResult::Rejected;
        }
        // Drain at most the two surfaces in this job's pool. Never replay a
        // previous texture or return a frame older than an intervening GDI draw.
        ComPtr<IDirect3D11CaptureFrame> frame;
        for (int i = 0; i < 2; ++i) {
            ComPtr<IDirect3D11CaptureFrame> next;
            if (FAILED(pool->TryGetNextFrame(&next))) {
                return GraphicsResult::Rejected;
            }
            if (!next) {
                break;
            }
            CloseObject(frame);
            frame = next;
        }
        if (!frame) {
            return GraphicsResult::Idle;
        }
        const GraphicsResult result = CopyFrame(frame.Get(), pixels);
        CloseObject(frame);
        return result;
    }

    int64_t last = 0;
private:
    GraphicsResult CopyFrame(IDirect3D11CaptureFrame* frame, void* pixels) {
        SizeInt32 content = {};
        ABI::Windows::Foundation::TimeSpan stamp = {};
        if (FAILED(frame->get_ContentSize(&content)) || content.Width != size.Width || content.Height != size.Height ||
            FAILED(frame->get_SystemRelativeTime(&stamp))) {
            return GraphicsResult::Rejected;
        }
        const int64_t age = Timestamp() - stamp.Duration;
        constexpr int64_t maximumAge = 33 * 10000; // TimeSpan units, 100 ns each
        if (stamp.Duration <= last || age < 0 || age > maximumAge) {
            return GraphicsResult::Idle;
        }
        ComPtr<IDirect3DSurface> surface;
        ComPtr<IDirect3DDxgiInterfaceAccess> access;
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(frame->get_Surface(&surface)) || FAILED(surface.As(&access)) ||
            FAILED(access->GetInterface(IID_PPV_ARGS(&texture)))) {
            return GraphicsResult::Rejected;
        }
        D3D11_TEXTURE2D_DESC spec = {};
        texture->GetDesc(&spec);
        if (spec.Width != static_cast<UINT>(size.Width) || spec.Height != static_cast<UINT>(size.Height) ||
            spec.Format != DXGI_FORMAT_B8G8R8A8_UNORM || spec.MipLevels != 1 || spec.ArraySize != 1 || spec.SampleDesc.Count != 1) {
            return GraphicsResult::Rejected;
        }
        context->CopyResource(staging.Get(), texture.Get());
        D3D11_MAPPED_SUBRESOURCE data = {};
        if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &data))) {
            return GraphicsResult::Rejected;
        }
        const size_t stride = static_cast<size_t>(size.Width) * 4;
        const bool valid = data.pData && data.RowPitch >= stride;
        if (valid) {
            for (int y = 0; y < size.Height; ++y) {
                memcpy(static_cast<char*>(pixels) + stride * y,
                       static_cast<const char*>(data.pData) + static_cast<size_t>(data.RowPitch) * y, stride);
            }
        }
        context->Unmap(staging.Get(), 0);
        last = stamp.Duration;
        return valid && ExactClient() ? GraphicsResult::Frame : GraphicsResult::Rejected;
    }

    Runtime runtime;
    Thread prepare;
    HRESULT initialized = S_FALSE;
    DWORD owner = 0;
    HWND window;
    SizeInt32 size;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> staging;
    ComPtr<IDirect3D11CaptureFramePool> pool;
    ComPtr<IGraphicsCaptureSession> session;
};

EmulatorGraphics::EmulatorGraphics() = default;
EmulatorGraphics::~EmulatorGraphics() = default;

void EmulatorGraphics::Open(void* window, unsigned long owner, int width, int height) {
    state.Reset(new State(static_cast<HWND>(window), owner, width, height));
    if (!state->Begin()) {
        state.Reset();
    }
}

GraphicsResult EmulatorGraphics::Read(void* pixels) {
    return state ? state->Read(pixels) : GraphicsResult::Idle;
}

void EmulatorGraphics::MarkDrawn() {
    if (state) {
        state->last = Timestamp();
    }
}

}  // namespace HarmonyMcp
