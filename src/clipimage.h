// DIB/PNG conversion for clipboard images through WIC, so stored images are compressed PNG and paste hands
// apps a CF_DIB. AGPL-3.0, as Tinycast. Caller must have COM initialized.
#pragma once
#include <windows.h>
#include <objbase.h>
#include <ole2.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>
#pragma comment(lib, "windowscodecs")
#pragma comment(lib, "ole32")
#pragma comment(lib, "uuid")

namespace clipimage {

inline bool pngSize(const BYTE* p, size_t n, int& width, int& height) {
    static const BYTE sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (n < 24 || memcmp(p, sig, 8) != 0 || memcmp(p + 12, "IHDR", 4) != 0) return false;
    auto be32 = [&](size_t at) {
        return ((UINT32)p[at] << 24) | ((UINT32)p[at + 1] << 16) | ((UINT32)p[at + 2] << 8) | (UINT32)p[at + 3];
    };
    if (be32(8) != 13) return false;
    UINT32 w = be32(16), h = be32(20);
    if (!w || !h || w > 100000 || h > 100000) return false;
    width = (int)w;
    height = (int)h;
    return true;
}

inline bool dibSize(const BYTE* p, size_t n, int& width, int& height) {
    if (n < 40) return false;
    DWORD headerSize;
    memcpy(&headerSize, p, sizeof headerSize);
    if (headerSize < 40 || headerSize > n) return false;
    LONG w, h;
    memcpy(&w, p + 4, sizeof w);
    memcpy(&h, p + 8, sizeof h);
    long long ah = (long long)h < 0 ? -(long long)h : (long long)h;
    if (w <= 0 || w > 100000 || ah <= 0 || ah > 100000) return false;
    width = w;
    height = (int)ah;
    return true;
}

template <class T>
inline void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

// Wraps CF_DIB bytes in a BMP file header, decodes it and re-encodes it as PNG.
inline bool dibToPng(const void* dibData, size_t dibLen, std::vector<BYTE>& png, int& width, int& height) {
    const BYTE* dib = (const BYTE*)dibData;
    if (!dibData || dibLen > (256u << 20) || !dibSize(dib, dibLen, width, height)) return false;
    DWORD headerSize;
    WORD bpp;
    DWORD compression = 0, clrUsed = 0;
    memcpy(&headerSize, dib, sizeof headerSize);
    memcpy(&bpp, dib + 14, sizeof bpp);
    memcpy(&compression, dib + 16, sizeof compression);
    memcpy(&clrUsed, dib + 32, sizeof clrUsed);
    size_t offset = headerSize;
    bool hasAlpha = false;
    if (headerSize >= 56) {
        DWORD alphaMask = 0;
        memcpy(&alphaMask, dib + 52, sizeof alphaMask);
        hasAlpha = alphaMask != 0;
    } else if (headerSize == 40 && (compression == 3 || compression == 6)) {
        size_t masks = compression == 6 ? 16 : 12;
        if (dibLen < offset + masks) return false;
        offset += masks;
        if (compression == 6) {
            DWORD alphaMask = 0;
            memcpy(&alphaMask, dib + 52, sizeof alphaMask);
            hasAlpha = alphaMask != 0;
        }
    }
    if (bpp <= 8) {
        size_t colors = clrUsed ? clrUsed : ((size_t)1 << bpp);
        if (colors > 256) colors = 256;
        offset += colors * 4;
    }
    if (offset > dibLen) return false;

    std::vector<BYTE> file(sizeof(BITMAPFILEHEADER) + dibLen);
    BITMAPFILEHEADER fh{};
    fh.bfType = 0x4D42;
    fh.bfSize = (DWORD)file.size();
    fh.bfOffBits = (DWORD)(sizeof(BITMAPFILEHEADER) + offset);
    memcpy(file.data(), &fh, sizeof fh);
    memcpy(file.data() + sizeof fh, dib, dibLen);

    IWICImagingFactory* factory = nullptr;
    IWICStream* inStream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    IWICBitmap* bitmap = nullptr;
    IStream* memStream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* outFrame = nullptr;
    std::vector<BYTE> pixels;
    bool ok = false;
    do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            break;
        if (FAILED(factory->CreateStream(&inStream)) ||
            FAILED(inStream->InitializeFromMemory(file.data(), (DWORD)file.size())))
            break;
        if (FAILED(factory->CreateDecoderFromStream(inStream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
            break;
        if (FAILED(decoder->GetFrame(0, &frame))) break;
        UINT w = 0, h = 0;
        if (FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 100000 || h > 100000) break;
        if (FAILED(factory->CreateFormatConverter(&converter))) break;
        if (FAILED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                         WICBitmapPaletteTypeCustom)))
            break;
        pixels.resize((size_t)w * h * 4);
        if (FAILED(converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data()))) break;
        if (!hasAlpha)
            for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
        if (FAILED(factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGRA, w * 4, (UINT)pixels.size(),
                                                   pixels.data(), &bitmap)))
            break;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memStream))) break;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) break;
        if (FAILED(encoder->Initialize(memStream, WICBitmapEncoderNoCache))) break;
        if (FAILED(encoder->CreateNewFrame(&outFrame, nullptr))) break;
        if (FAILED(outFrame->Initialize(nullptr))) break;
        outFrame->SetSize(w, h);
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        outFrame->SetPixelFormat(&format);
        if (FAILED(outFrame->WriteSource(bitmap, nullptr)) || FAILED(outFrame->Commit()) ||
            FAILED(encoder->Commit()))
            break;
        STATSTG stat{};
        HGLOBAL mem = nullptr;
        if (FAILED(memStream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart <= 0 ||
            FAILED(GetHGlobalFromStream(memStream, &mem)) || !mem)
            break;
        void* raw = GlobalLock(mem);
        if (!raw) break;
        size_t len = (size_t)stat.cbSize.QuadPart;
        if (len > GlobalSize(mem)) {
            GlobalUnlock(mem);
            break;
        }
        png.assign((BYTE*)raw, (BYTE*)raw + len);
        GlobalUnlock(mem);
        width = (int)w;
        height = (int)h;
        ok = true;
    } while (0);
    release(outFrame);
    release(encoder);
    release(memStream);
    release(bitmap);
    release(converter);
    release(frame);
    release(decoder);
    release(inStream);
    release(factory);
    return ok;
}

// Decodes any WIC-readable image (PNG here) into a bottom-up 32bpp CF_DIB.
inline bool pngToDib(const void* pngData, size_t pngLen, std::vector<BYTE>& dib, int& width, int& height) {
    if (!pngData || !pngLen || pngLen > MAXDWORD) return false;
    std::vector<BYTE> input((const BYTE*)pngData, (const BYTE*)pngData + pngLen);
    IWICImagingFactory* factory = nullptr;
    IWICStream* inStream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    std::vector<BYTE> pixels;
    bool ok = false;
    do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            break;
        if (FAILED(factory->CreateStream(&inStream)) ||
            FAILED(inStream->InitializeFromMemory(input.data(), (DWORD)input.size())))
            break;
        if (FAILED(factory->CreateDecoderFromStream(inStream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
            break;
        if (FAILED(decoder->GetFrame(0, &frame))) break;
        UINT w = 0, h = 0;
        if (FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 100000 || h > 100000) break;
        if ((unsigned long long)w * h * 4 > (128u << 20)) break;
        if (FAILED(factory->CreateFormatConverter(&converter))) break;
        if (FAILED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                         WICBitmapPaletteTypeCustom)))
            break;
        pixels.resize((size_t)w * h * 4);
        if (FAILED(converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data()))) break;
        BITMAPINFOHEADER bi{};
        bi.biSize = sizeof bi;
        bi.biWidth = (LONG)w;
        bi.biHeight = (LONG)h;  // positive: bottom-up, as CF_DIB expects
        bi.biPlanes = 1;
        bi.biBitCount = 32;
        bi.biCompression = BI_RGB;
        bi.biSizeImage = (DWORD)pixels.size();
        dib.resize(sizeof bi + pixels.size());
        memcpy(dib.data(), &bi, sizeof bi);
        for (UINT y = 0; y < h; ++y)
            memcpy(dib.data() + sizeof bi + (size_t)(h - 1 - y) * w * 4, pixels.data() + (size_t)y * w * 4, w * 4);
        width = (int)w;
        height = (int)h;
        ok = true;
    } while (0);
    release(converter);
    release(frame);
    release(decoder);
    release(inStream);
    release(factory);
    return ok;
}

// Decodes a PNG and scales it to fit a box x box square, returning premultiplied BGRA pixels for a transparent DIB.
inline bool pngThumbnail(const void* pngData, size_t pngLen, int box, int& width, int& height,
                         std::vector<BYTE>& pixels) {
    if (!pngData || !pngLen || pngLen > MAXDWORD || box <= 0) return false;
    std::vector<BYTE> input((const BYTE*)pngData, (const BYTE*)pngData + pngLen);
    IWICImagingFactory* factory = nullptr;
    IWICStream* inStream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = false;
    do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            break;
        if (FAILED(factory->CreateStream(&inStream)) ||
            FAILED(inStream->InitializeFromMemory(input.data(), (DWORD)input.size())))
            break;
        if (FAILED(factory->CreateDecoderFromStream(inStream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
            break;
        if (FAILED(decoder->GetFrame(0, &frame))) break;
        UINT w = 0, h = 0;
        if (FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 100000 || h > 100000) break;
        double scale = (std::min)((double)box / w, (double)box / h);
        UINT tw = (UINT)(std::max)(1L, std::lround(w * scale));
        UINT th = (UINT)(std::max)(1L, std::lround(h * scale));
        if (tw > (UINT)box) tw = (UINT)box;
        if (th > (UINT)box) th = (UINT)box;
        if (FAILED(factory->CreateBitmapScaler(&scaler))) break;
        if (FAILED(scaler->Initialize(frame, tw, th, WICBitmapInterpolationModeFant))) break;
        if (FAILED(factory->CreateFormatConverter(&converter))) break;
        if (FAILED(converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                         WICBitmapPaletteTypeCustom)))
            break;
        pixels.resize((size_t)tw * th * 4);
        if (FAILED(converter->CopyPixels(nullptr, tw * 4, (UINT)pixels.size(), pixels.data()))) break;
        width = (int)tw;
        height = (int)th;
        ok = true;
    } while (0);
    release(converter);
    release(scaler);
    release(frame);
    release(decoder);
    release(inStream);
    release(factory);
    return ok;
}

}  // namespace clipimage
