// Camera support: pure frame/geometry logic, error mapping, PNG encoding and photo file naming.
// Port of Tinycast's Features/Camera (the window and Media Foundation code live in cameraui.h).
// AGPL-3.0, as Tinycast. Caller must have COM initialized for WIC encoding.
#pragma once
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <wincodec.h>
#include <mferror.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "clipimage.h"
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "uuid")
#pragma comment(lib, "windowscodecs")

namespace camera {

// 32-bit RGB delivered by Media Foundation is BGRX in memory, like a 32bpp BI_RGB DIB.
// Frames here are tightly packed, top-down BGRA with alpha set to 255 so GDI and WIC can both use them.
struct Frame {
    int width = 0, height = 0;
    std::vector<BYTE> bgra;
};

enum class Status { Ok, NoCamera, Denied, InUse, Failed };

inline Status classify(HRESULT hr) {
    if (SUCCEEDED(hr)) return Status::Ok;
    if (hr == E_ACCESSDENIED || hr == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED)) return Status::Denied;
    switch ((unsigned long)hr) {
    case (unsigned long)MF_E_NO_CAPTURE_DEVICES_AVAILABLE:
        return Status::NoCamera;
    case (unsigned long)MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED:
    case (unsigned long)MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED:
    case (unsigned long)MF_E_VIDEO_DEVICE_LOCKED:
    case (unsigned long)HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION):
    case (unsigned long)HRESULT_FROM_WIN32(ERROR_BUSY):
        return Status::InUse;
    default:
        return Status::Failed;
    }
}

inline const wchar_t* message(Status status) {
    switch (status) {
    case Status::Ok:
        return L"Starting camera...";
    case Status::NoCamera:
        return L"No camera found.";
    case Status::Denied:
        return L"NanoCast has no access to the camera.\n\nTurn on camera access for desktop apps in "
               L"Settings > Privacy & security > Camera.";
    case Status::InUse:
        return L"The camera is in use by another app.";
    case Status::Failed:
        break;
    }
    return L"Couldn't start the camera.";
}

// src points at the top row of the image; stride may be negative for bottom-up buffers, as
// IMF2DBuffer::Lock2D reports it. Output is top-down BGRA with a tightly packed positive stride.
inline bool convertToFrame(const BYTE* src, int width, int height, int stride, bool mirror, Frame& out) {
    if (!src || width <= 0 || height <= 0 || stride == 0 || width > 16384 || height > 16384) return false;
    const int absStride = stride < 0 ? -stride : stride;
    const size_t rowBytes = (size_t)width * 4;
    if ((size_t)absStride < rowBytes) return false;
    const size_t total = rowBytes * (size_t)height;
    if (total > (256u << 20)) return false;
    out.width = width;
    out.height = height;
    out.bgra.resize(total);
    for (int y = 0; y < height; ++y) {
        const BYTE* row = src + (ptrdiff_t)y * stride;
        BYTE* dst = out.bgra.data() + (size_t)y * rowBytes;
        if (!mirror) {
            memcpy(dst, row, rowBytes);
        } else {
            for (int x = 0; x < width; ++x) {
                const BYTE* p = row + (size_t)(width - 1 - x) * 4;
                memcpy(dst + (size_t)x * 4, p, 4);
            }
        }
        for (int x = 0; x < width; ++x) dst[(size_t)x * 4 + 3] = 255;
    }
    return true;
}

inline void mirrorFrame(Frame& frame) {
    if (frame.width <= 0 || frame.height <= 0 || frame.bgra.size() != (size_t)frame.width * frame.height * 4) return;
    const size_t rowBytes = (size_t)frame.width * 4;
    for (int y = 0; y < frame.height; ++y) {
        BYTE* row = frame.bgra.data() + (size_t)y * rowBytes;
        for (int x = 0; x < frame.width / 2; ++x) {
            BYTE* a = row + (size_t)x * 4;
            BYTE* b = row + (size_t)(frame.width - 1 - x) * 4;
            for (int c = 0; c < 4; ++c) std::swap(a[c], b[c]);
        }
    }
}

// Centered rectangle that fits the image inside the area without cropping.
inline RECT aspectFitRect(int imageW, int imageH, int areaW, int areaH) {
    if (imageW <= 0 || imageH <= 0 || areaW <= 0 || areaH <= 0) return RECT{0, 0, 0, 0};
    long long w = areaW, h = (long long)areaW * imageH / imageW;
    if (h > areaH) {
        h = areaH;
        w = (long long)areaH * imageW / imageH;
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    const int left = (areaW - (int)w) / 2, top = (areaH - (int)h) / 2;
    return RECT{left, top, left + (int)w, top + (int)h};
}

struct FrameSize {
    int width = 0, height = 0;
};

// Picks the highest-resolution candidate for a still photo; invalid sizes are ignored.
inline FrameSize largestFrame(const std::vector<FrameSize>& sizes) {
    FrameSize best;
    long long bestArea = 0;
    for (const FrameSize& size : sizes) {
        if (size.width <= 0 || size.height <= 0) continue;
        const long long area = (long long)size.width * size.height;
        if (area > bestArea ||
            (area == bestArea && (size.width > best.width || (size.width == best.width && size.height > best.height)))) {
            best = size;
            bestArea = area;
        }
    }
    return best;
}

inline std::wstring photoFileName(const SYSTEMTIME& when, int suffix = 0) {
    wchar_t buf[64];
    if (suffix > 0)
        swprintf_s(buf, L"Camera-%04u%02u%02u-%02u%02u%02u-%d.png", (unsigned)when.wYear, (unsigned)when.wMonth,
                   (unsigned)when.wDay, (unsigned)when.wHour, (unsigned)when.wMinute, (unsigned)when.wSecond, suffix);
    else
        swprintf_s(buf, L"Camera-%04u%02u%02u-%02u%02u%02u.png", (unsigned)when.wYear, (unsigned)when.wMonth,
                   (unsigned)when.wDay, (unsigned)when.wHour, (unsigned)when.wMinute, (unsigned)when.wSecond);
    return buf;
}

inline std::wstring picturesDir() {
    PWSTR known = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &known)) && known) {
        dir = known;
        CoTaskMemFree(known);
    }
    if (dir.empty()) {
        wchar_t profile[MAX_PATH];
        if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) - 1u < MAX_PATH - 1u)
            dir = std::wstring(profile) + L"\\Pictures";
    }
    return dir.empty() ? L"" : dir + L"\\NanoCast";
}

inline bool encodePng(const Frame& frame, std::vector<BYTE>& png) {
    const int width = frame.width, height = frame.height;
    if (width <= 0 || height <= 0 || width > 100000 || height > 100000) return false;
    const size_t expected = (size_t)width * height * 4;
    if (frame.bgra.size() != expected || expected > MAXDWORD) return false;
    IWICImagingFactory* factory = nullptr;
    IWICBitmap* bitmap = nullptr;
    IStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* outFrame = nullptr;
    bool ok = false;
    do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            break;
        if (FAILED(factory->CreateBitmapFromMemory((UINT)width, (UINT)height, GUID_WICPixelFormat32bppBGRA,
                                                   (UINT)width * 4, (UINT)frame.bgra.size(),
                                                   const_cast<BYTE*>(frame.bgra.data()), &bitmap)))
            break;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) break;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) break;
        if (FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) break;
        if (FAILED(encoder->CreateNewFrame(&outFrame, nullptr))) break;
        if (FAILED(outFrame->Initialize(nullptr))) break;
        if (FAILED(outFrame->SetSize((UINT)width, (UINT)height))) break;
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        if (FAILED(outFrame->SetPixelFormat(&format))) break;
        if (FAILED(outFrame->WriteSource(bitmap, nullptr))) break;
        if (FAILED(outFrame->Commit()) || FAILED(encoder->Commit())) break;
        STATSTG stat{};
        HGLOBAL mem = nullptr;
        if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart <= 0 ||
            stat.cbSize.QuadPart > MAXDWORD || FAILED(GetHGlobalFromStream(stream, &mem)) || !mem)
            break;
        if (void* raw = GlobalLock(mem)) {
            const size_t len = (size_t)stat.cbSize.QuadPart;
            if (len <= GlobalSize(mem)) {
                png.assign((const BYTE*)raw, (const BYTE*)raw + len);
                ok = !png.empty();
            }
            GlobalUnlock(mem);
        }
    } while (0);
    clipimage::release(outFrame);
    clipimage::release(encoder);
    clipimage::release(stream);
    clipimage::release(bitmap);
    clipimage::release(factory);
    return ok;
}

// Writes Pictures\NanoCast\Camera-YYYYMMDD-HHMMSS.png, adding -2, -3... on a same-second collision.
inline bool savePng(const std::wstring& dir, const SYSTEMTIME& when, const Frame& frame, std::wstring& outPath) {
    if (dir.empty()) return false;
    std::vector<BYTE> png;
    if (!encodePng(frame, png)) return false;
    CreateDirectoryW(dir.c_str(), nullptr);
    for (int suffix = 0; suffix < 1000; suffix += (suffix == 0 ? 2 : 1)) {
        std::wstring path = dir + L"\\" + photoFileName(when, suffix);
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) continue;
            return false;
        }
        DWORD written = 0;
        const bool ok = WriteFile(file, png.data(), (DWORD)png.size(), &written, nullptr) && written == png.size();
        CloseHandle(file);
        if (!ok) {
            DeleteFileW(path.c_str());
            return false;
        }
        outPath = std::move(path);
        return true;
    }
    return false;
}

inline std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

inline bool boolValue(const std::wstring& value) {
    std::wstring v = trim(value);
    for (auto& c : v) c = (wchar_t)towlower(c);
    return v == L"1" || v == L"on" || v == L"true" || v == L"yes";
}

// [Camera] section as GetPrivateProfileSectionW returns it; enabled=0/absent leaves the feature off.
inline bool enabledFromSection(const std::wstring& section) {
    size_t at = 0;
    while (at < section.size()) {
        size_t end = section.find(L'\0', at);
        if (end == std::wstring::npos) end = section.size();
        std::wstring line = section.substr(at, end - at);
        at = end + 1;
        const size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = trim(line.substr(0, eq));
        for (auto& c : key) c = (wchar_t)towlower(c);
        if (key == L"enabled") return boolValue(line.substr(eq + 1));
    }
    return false;
}

}  // namespace camera
