// Offscreen screenshots for Slate: a 32bpp top-down DIB surface to paint into, saved as PNG or BMP
// through Windows Imaging Component (WIC). Header-only, no extra dependencies beyond system DLLs.
// Slate header: extracted from NanoCast for Windows, licensed under the GNU AGPL-3.0 (see LICENSE).
#pragma once
#include <windows.h>
#include <wincodec.h>
#include <cwchar>
#include <string.h>
#include <vector>
#pragma comment(lib, "windowscodecs")
#pragma comment(lib, "ole32")

namespace shot {

class Surface {
public:
    Surface() = default;
    ~Surface() { reset(); }
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    // Creates a top-down BI_RGB 32bpp DIB section with a compatible memory DC, filled with bg.
    bool create(int width, int height, COLORREF bg = RGB(0, 0, 0)) {
        reset();
        if (width <= 0 || height <= 0) return false;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = width;
        bi.bmiHeader.biHeight = -height;  // top-down rows
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        if (!screen) return false;
        HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HDC dc = bmp ? CreateCompatibleDC(screen) : nullptr;
        ReleaseDC(nullptr, screen);
        if (!bmp || !dc || !bits) {
            if (dc) DeleteDC(dc);
            if (bmp) DeleteObject(bmp);
            return false;
        }
        HGDIOBJ old = SelectObject(dc, bmp);
        if (!old || old == HGDI_ERROR) {
            DeleteDC(dc);
            DeleteObject(bmp);
            return false;
        }
        width_ = width;
        height_ = height;
        dc_ = dc;
        bmp_ = bmp;
        old_ = old;
        bits_ = static_cast<DWORD*>(bits);
        RECT all{0, 0, width, height};
        SetDCBrushColor(dc_, bg);
        FillRect(dc_, &all, (HBRUSH)GetStockObject(DC_BRUSH));
        return true;
    }

    void reset() {
        if (dc_) {
            if (old_) SelectObject(dc_, old_);
            DeleteDC(dc_);
        }
        if (bmp_) DeleteObject(bmp_);
        dc_ = nullptr;
        bmp_ = nullptr;
        old_ = nullptr;
        bits_ = nullptr;
        width_ = height_ = 0;
    }

    bool valid() const { return dc_ != nullptr; }
    int width() const { return width_; }
    int height() const { return height_; }
    HDC dc() const { return dc_; }
    HBITMAP bitmap() const { return bmp_; }

    // Finishes pending GDI drawing before reading pixels or encoding.
    void flush() { if (dc_) GdiFlush(); }

    // Top-down 0x00RRGGBB pixels (32bpp BI_RGB memory layout: B, G, R, 0).
    DWORD* pixels() { return bits_; }
    const DWORD* pixels() const { return bits_; }

    COLORREF pixel(int x, int y) const {
        if (!bits_ || x < 0 || y < 0 || x >= width_ || y >= height_) return CLR_INVALID;
        DWORD p = bits_[(size_t)y * (size_t)width_ + (size_t)x];
        return RGB((p >> 16) & 0xFF, (p >> 8) & 0xFF, p & 0xFF);
    }

private:
    HDC dc_ = nullptr;
    HBITMAP bmp_ = nullptr;
    HGDIOBJ old_ = nullptr;
    DWORD* bits_ = nullptr;
    int width_ = 0, height_ = 0;
};

namespace detail {

template <class T>
class Com {
public:
    Com() = default;
    ~Com() { reset(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    T** put() {
        reset();
        return &p_;
    }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    void reset() {
        if (p_) {
            p_->Release();
            p_ = nullptr;
        }
    }

private:
    T* p_ = nullptr;
};

inline bool encode(const Surface& img, const wchar_t* path, REFGUID container) {
    if (!img.valid() || !path || !*path) return false;
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool uninitialize = false;
    if (init == RPC_E_CHANGED_MODE) {
        // COM is already initialized with another apartment model; WIC works with it.
    } else if (FAILED(init)) {
        return false;
    } else {
        uninitialize = true;
    }
    bool ok = false;
    {
        GdiFlush();
        Com<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put())))) {
            Com<IWICStream> stream;
            if (SUCCEEDED(factory->CreateStream(stream.put())) &&
                SUCCEEDED(stream->InitializeFromFilename(path, GENERIC_WRITE))) {
                Com<IWICBitmapEncoder> encoder;
                if (SUCCEEDED(factory->CreateEncoder(container, nullptr, encoder.put())) &&
                    SUCCEEDED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache))) {
                    Com<IWICBitmapFrameEncode> frame;
                    if (SUCCEEDED(encoder->CreateNewFrame(frame.put(), nullptr)) &&
                        SUCCEEDED(frame->Initialize(nullptr))) {
                        int w = img.width(), h = img.height();
                        WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
                        if (SUCCEEDED(frame->SetSize((UINT)w, (UINT)h)) &&
                            SUCCEEDED(frame->SetPixelFormat(&format)) &&
                            IsEqualGUID(format, GUID_WICPixelFormat24bppBGR)) {
                            int stride = (w * 3 + 3) & ~3;
                            std::vector<BYTE> rows((size_t)stride * (size_t)h);
                            const DWORD* px = img.pixels();
                            for (int y = 0; y < h; ++y) {
                                const DWORD* src = px + (size_t)y * (size_t)w;
                                BYTE* dst = rows.data() + (size_t)y * (size_t)stride;
                                for (int x = 0; x < w; ++x) {
                                    DWORD p = src[x];
                                    dst[(size_t)x * 3] = (BYTE)(p & 0xFF);
                                    dst[(size_t)x * 3 + 1] = (BYTE)((p >> 8) & 0xFF);
                                    dst[(size_t)x * 3 + 2] = (BYTE)((p >> 16) & 0xFF);
                                }
                            }
                            if (SUCCEEDED(frame->WritePixels((UINT)h, (UINT)stride, (UINT)rows.size(), rows.data())) &&
                                SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()))
                                ok = true;
                        }
                    }
                }
            }
        }
    }
    if (uninitialize) CoUninitialize();
    return ok;
}

}  // namespace detail

inline bool savePng(const Surface& img, const wchar_t* path) {
    return detail::encode(img, path, GUID_ContainerFormatPng);
}

inline bool saveBmp(const Surface& img, const wchar_t* path) {
    return detail::encode(img, path, GUID_ContainerFormatBmp);
}

// Picks BMP for a .bmp path and PNG for everything else.
inline bool save(const Surface& img, const wchar_t* path) {
    const wchar_t* ext = path ? wcsrchr(path, L'.') : nullptr;
    if (ext && _wcsicmp(ext, L".bmp") == 0) return saveBmp(img, path);
    return savePng(img, path);
}

}  // namespace shot
