#include "Screenshot.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wincodec.h>
#include <objidl.h>

namespace {
    using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
    PresentFn g_originalPresent = nullptr;

    struct Frame {
        std::vector<std::uint8_t> pixels;   // raw rows as copied from the GPU
        UINT width = 0;
        UINT height = 0;
        UINT rowPitch = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        std::string error;
    };

    std::mutex g_lock;
    std::condition_variable g_cv;
    std::atomic<bool> g_requested{ false };
    bool g_ready = false;
    Frame g_frame;

    template <class T>
    struct ComPtr {
        T* p = nullptr;
        ~ComPtr() { if (p) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() const { return p; }
        explicit operator bool() const { return p != nullptr; }
    };

    // Runs inside Present on the render thread: copy the back buffer to CPU memory.
    void GrabBackBuffer(IDXGISwapChain* a_swap, Frame& a_out) {
        ComPtr<ID3D11Texture2D> back;
        if (FAILED(a_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back) {
            a_out.error = "no back buffer";
            return;
        }
        D3D11_TEXTURE2D_DESC desc{};
        back->GetDesc(&desc);
        ComPtr<ID3D11Device> dev;
        back->GetDevice(&dev);
        if (!dev) { a_out.error = "no device"; return; }
        ComPtr<ID3D11DeviceContext> ctx;
        dev->GetImmediateContext(&ctx);
        if (!ctx) { a_out.error = "no context"; return; }

        ID3D11Texture2D* source = back.p;
        ComPtr<ID3D11Texture2D> resolved;
        if (desc.SampleDesc.Count > 1) {
            D3D11_TEXTURE2D_DESC rd = desc;
            rd.SampleDesc.Count = 1;
            rd.SampleDesc.Quality = 0;
            rd.Usage = D3D11_USAGE_DEFAULT;
            rd.BindFlags = 0;
            rd.CPUAccessFlags = 0;
            rd.MiscFlags = 0;
            if (FAILED(dev->CreateTexture2D(&rd, nullptr, &resolved))) { a_out.error = "resolve texture failed"; return; }
            ctx->ResolveSubresource(resolved.p, 0, back.p, 0, desc.Format);
            source = resolved.p;
        }

        D3D11_TEXTURE2D_DESC sd = desc;
        sd.SampleDesc.Count = 1;
        sd.SampleDesc.Quality = 0;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sd.MiscFlags = 0;
        sd.MipLevels = 1;
        sd.ArraySize = 1;
        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(dev->CreateTexture2D(&sd, nullptr, &staging))) { a_out.error = "staging texture failed"; return; }
        ctx->CopyResource(staging.p, source);

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(staging.p, 0, D3D11_MAP_READ, 0, &mapped))) { a_out.error = "map failed"; return; }
        a_out.width = desc.Width;
        a_out.height = desc.Height;
        a_out.rowPitch = mapped.RowPitch;
        a_out.format = desc.Format;
        a_out.pixels.resize(static_cast<std::size_t>(mapped.RowPitch) * desc.Height);
        std::memcpy(a_out.pixels.data(), mapped.pData, a_out.pixels.size());
        ctx->Unmap(staging.p, 0);
    }

    HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* a_swap, UINT a_sync, UINT a_flags) {
        if (g_requested.exchange(false)) {
            Frame f;
            try {
                GrabBackBuffer(a_swap, f);
            } catch (...) {
                f.error = "exception while copying the screen";
            }
            {
                std::lock_guard l(g_lock);
                g_frame = std::move(f);
                g_ready = true;
            }
            g_cv.notify_all();
        }
        return g_originalPresent(a_swap, a_sync, a_flags);
    }

    float HalfToFloat(std::uint16_t h) {
        const std::uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
        float v;
        if (exp == 0) v = std::ldexp(static_cast<float>(mant), -24);
        else if (exp == 31) v = mant ? 0.0f : 65504.0f;
        else v = std::ldexp(static_cast<float>(mant | 0x400), static_cast<int>(exp) - 25);
        return sign ? -v : v;
    }

    // Reads one pixel as 0..255 RGB.
    bool ReadRGB(const Frame& f, UINT x, UINT y, float& r, float& g, float& b) {
        const std::uint8_t* row = f.pixels.data() + static_cast<std::size_t>(y) * f.rowPitch;
        switch (f.format) {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: {
            const auto* p = row + x * 4;
            r = p[0]; g = p[1]; b = p[2];
            return true;
        }
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8X8_UNORM:
        case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: {
            const auto* p = row + x * 4;
            b = p[0]; g = p[1]; r = p[2];
            return true;
        }
        case DXGI_FORMAT_R10G10B10A2_UNORM:
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: {
            std::uint32_t v;
            std::memcpy(&v, row + x * 4, 4);
            r = static_cast<float>(v & 0x3FF) * 255.0f / 1023.0f;
            g = static_cast<float>((v >> 10) & 0x3FF) * 255.0f / 1023.0f;
            b = static_cast<float>((v >> 20) & 0x3FF) * 255.0f / 1023.0f;
            return true;
        }
        case DXGI_FORMAT_R16G16B16A16_FLOAT: {
            std::uint16_t c[4];
            std::memcpy(c, row + x * 8, 8);
            auto conv = [](float lin) {   // linear (scRGB) to sRGB-ish
                lin = std::clamp(lin, 0.0f, 1.0f);
                return std::pow(lin, 1.0f / 2.2f) * 255.0f;
            };
            r = conv(HalfToFloat(c[0])); g = conv(HalfToFloat(c[1])); b = conv(HalfToFloat(c[2]));
            return true;
        }
        default:
            return false;
        }
    }

    // Box-filter downscale into 24-bit BGR rows (what WIC's JPEG encoder takes).
    bool ToBGR(const Frame& f, int a_maxWidth, std::vector<std::uint8_t>& out, UINT& ow, UINT& oh, std::string& err) {
        float tr, tg, tb;
        if (!ReadRGB(f, 0, 0, tr, tg, tb)) {
            err = std::format("unsupported screen format {}", static_cast<int>(f.format));
            return false;
        }
        ow = std::min<UINT>(f.width, static_cast<UINT>(a_maxWidth));
        oh = std::max<UINT>(1, static_cast<UINT>(static_cast<std::uint64_t>(f.height) * ow / f.width));
        const UINT stride = (ow * 3 + 3) & ~3u;
        out.assign(static_cast<std::size_t>(stride) * oh, 0);
        for (UINT y = 0; y < oh; ++y) {
            const UINT y0 = static_cast<UINT>(static_cast<std::uint64_t>(y) * f.height / oh);
            const UINT y1 = std::max(y0 + 1, static_cast<UINT>(static_cast<std::uint64_t>(y + 1) * f.height / oh));
            for (UINT x = 0; x < ow; ++x) {
                const UINT x0 = static_cast<UINT>(static_cast<std::uint64_t>(x) * f.width / ow);
                const UINT x1 = std::max(x0 + 1, static_cast<UINT>(static_cast<std::uint64_t>(x + 1) * f.width / ow));
                float sr = 0, sg = 0, sb = 0;
                int n = 0;
                // Sample at most 4x4 points per output pixel (enough for a preview, fast for 4K).
                const UINT stepY = std::max(1u, (y1 - y0) / 4), stepX = std::max(1u, (x1 - x0) / 4);
                for (UINT yy = y0; yy < y1 && yy < f.height; yy += stepY)
                    for (UINT xx = x0; xx < x1 && xx < f.width; xx += stepX) {
                        float r, g, b;
                        ReadRGB(f, xx, yy, r, g, b);
                        sr += r; sg += g; sb += b;
                        ++n;
                    }
                if (n == 0) n = 1;
                auto* px = out.data() + static_cast<std::size_t>(y) * stride + x * 3;
                px[0] = static_cast<std::uint8_t>(std::clamp(sb / n, 0.0f, 255.0f));
                px[1] = static_cast<std::uint8_t>(std::clamp(sg / n, 0.0f, 255.0f));
                px[2] = static_cast<std::uint8_t>(std::clamp(sr / n, 0.0f, 255.0f));
            }
        }
        return true;
    }

    bool EncodeJpeg(const std::vector<std::uint8_t>& bgr, UINT w, UINT h, std::vector<std::uint8_t>& jpeg, std::string& err) {
        const HRESULT coinit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool uninit = SUCCEEDED(coinit);
        bool ok = false;
        do {
            ComPtr<IWICImagingFactory> factory;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory.p)))) { err = "WIC unavailable"; break; }
            ComPtr<IStream> stream;
            if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) { err = "stream failed"; break; }
            ComPtr<IWICBitmapEncoder> enc;
            if (FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc))) { err = "no JPEG encoder"; break; }
            if (FAILED(enc->Initialize(stream.p, WICBitmapEncoderNoCache))) { err = "encoder init failed"; break; }
            ComPtr<IWICBitmapFrameEncode> frame;
            ComPtr<IPropertyBag2> props;
            if (FAILED(enc->CreateNewFrame(&frame, &props))) { err = "frame failed"; break; }
            if (props) {
                PROPBAG2 opt{};
                wchar_t name[] = L"ImageQuality";
                opt.pstrName = name;
                VARIANT v;
                VariantInit(&v);
                v.vt = VT_R4;
                v.fltVal = 0.82f;
                props->Write(1, &opt, &v);
            }
            if (FAILED(frame->Initialize(props.p))) { err = "frame init failed"; break; }
            frame->SetSize(w, h);
            WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
            frame->SetPixelFormat(&fmt);
            const UINT stride = (w * 3 + 3) & ~3u;
            if (FAILED(frame->WritePixels(h, stride, static_cast<UINT>(bgr.size()), const_cast<BYTE*>(bgr.data())))) { err = "write failed"; break; }
            if (FAILED(frame->Commit()) || FAILED(enc->Commit())) { err = "commit failed"; break; }
            LARGE_INTEGER zero{};
            ULARGE_INTEGER end{};
            stream->Seek(zero, STREAM_SEEK_CUR, &end);
            HGLOBAL mem = nullptr;
            if (FAILED(GetHGlobalFromStream(stream.p, &mem)) || !mem) { err = "no memory"; break; }
            const void* data = GlobalLock(mem);
            if (!data) { err = "lock failed"; break; }
            jpeg.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + end.QuadPart);
            GlobalUnlock(mem);
            ok = true;
        } while (false);
        if (uninit) CoUninitialize();
        return ok;
    }

    std::string Base64(const std::vector<std::uint8_t>& in) {
        static constexpr char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve((in.size() + 2) / 3 * 4);
        std::size_t i = 0;
        for (; i + 2 < in.size(); i += 3) {
            const std::uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
            out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += tbl[v & 63];
        }
        if (i + 1 == in.size()) {
            const std::uint32_t v = in[i] << 16;
            out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += "==";
        } else if (i + 2 == in.size()) {
            const std::uint32_t v = (in[i] << 16) | (in[i + 1] << 8);
            out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += '=';
        }
        return out;
    }
}

namespace Screenshot {
    void InstallNow();

    // Present is hooked only when Sage first needs a screenshot: players who never use screenshots (or use an AI
    // that cannot see images) keep the graphics chain exactly as ENB, ReShade or frame generation set it up.
    void Install() {
        static std::once_flag once;
        std::call_once(once, [] { InstallNow(); });
    }

    void InstallNow() {
        auto* window = RE::BSGraphics::Renderer::GetCurrentRenderWindow();
        auto* swap = window ? reinterpret_cast<IDXGISwapChain*>(window->swapChain) : nullptr;
        if (!swap) {
            logger::warn("Screenshot: no swap chain, screen capture disabled");
            return;
        }
        auto** vtable = *reinterpret_cast<void***>(swap);
        constexpr std::size_t kPresentIndex = 8;
        DWORD old = 0;
        if (!VirtualProtect(&vtable[kPresentIndex], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) {
            logger::warn("Screenshot: could not hook Present");
            return;
        }
        g_originalPresent = reinterpret_cast<PresentFn>(vtable[kPresentIndex]);
        vtable[kPresentIndex] = reinterpret_cast<void*>(&HookedPresent);
        VirtualProtect(&vtable[kPresentIndex], sizeof(void*), old, &old);
        logger::info("Screenshot: Present hooked");
    }

    bool CaptureJpegBase64(int a_maxWidth, std::string& a_outBase64, std::string& a_error) {
        Install();
        if (!g_originalPresent) {
            a_error = "screen capture is not available";
            return false;
        }
        Frame frame;
        {
            std::unique_lock l(g_lock);
            g_ready = false;
            g_requested = true;
            if (!g_cv.wait_for(l, 3s, [] { return g_ready; })) {
                g_requested = false;
                a_error = "the game did not draw a frame in time";
                return false;
            }
            frame = std::move(g_frame);
        }
        if (!frame.error.empty()) {
            a_error = frame.error;
            return false;
        }
        std::vector<std::uint8_t> bgr, jpeg;
        UINT w = 0, h = 0;
        if (!ToBGR(frame, a_maxWidth, bgr, w, h, a_error)) return false;
        frame.pixels.clear();
        frame.pixels.shrink_to_fit();
        if (!EncodeJpeg(bgr, w, h, jpeg, a_error)) return false;
        a_outBase64 = Base64(jpeg);
        logger::info("Screenshot: {}x{} JPEG, {} KB", w, h, jpeg.size() / 1024);
        return true;
    }
}
