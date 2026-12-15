// Helper-process side of shell icons: SHCreateItemFromParsingName/GetImage run here instead of in the
// launcher so shell/XAML DLLs never load in the palette process. Started only as `nanocast.exe --icon-helper`
// while icons are loading; exits on stdin EOF. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <string>
#include "iconpipe.h"
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")

namespace iconworker {

namespace detail {

inline bool writeAll(HANDLE out, const char* data, size_t size) {
    while (size) {
        DWORD written = 0;
        if (!WriteFile(out, data, (DWORD)size, &written, nullptr) || written == 0) return false;
        data += written;
        size -= written;
    }
    return true;
}

inline std::string extract(const iconpipe::Request& request) {
    IShellItemImageFactory* factory = nullptr;
    HRESULT hr = SHCreateItemFromParsingName(request.name.c_str(), nullptr, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) return iconpipe::encodeFailed(FAILED(hr) ? (uint32_t)hr : (uint32_t)E_FAIL);
    HBITMAP bmp = nullptr;
    hr = factory->GetImage({(int)request.size, (int)request.size}, SIIGBF_ICONONLY, &bmp);
    factory->Release();
    if (FAILED(hr) || !bmp) {
        if (bmp) DeleteObject(bmp);
        return iconpipe::encodeFailed(FAILED(hr) ? (uint32_t)hr : (uint32_t)E_FAIL);
    }
    BITMAP bm{};
    if (!GetObjectW(bmp, sizeof bm, &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0 ||
        bm.bmWidth > (LONG)iconpipe::kMaxDim || bm.bmHeight > (LONG)iconpipe::kMaxDim) {
        DeleteObject(bmp);
        return iconpipe::encodeFailed((uint32_t)E_FAIL);
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = bm.bmWidth;
    info.bmiHeader.biHeight = -bm.bmHeight;  // top-down rows, ready for CreateDIBSection
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    std::string pixels((size_t)bm.bmWidth * (size_t)bm.bmHeight * 4, '\0');
    HDC dc = CreateCompatibleDC(nullptr);
    const int lines = dc ? GetDIBits(dc, bmp, 0, (UINT)bm.bmHeight, pixels.data(), &info, DIB_RGB_COLORS) : 0;
    if (dc) DeleteDC(dc);
    DeleteObject(bmp);
    if (lines != bm.bmHeight) return iconpipe::encodeFailed((uint32_t)E_FAIL);
    return iconpipe::encodeIcon((uint32_t)bm.bmWidth, (uint32_t)bm.bmHeight, pixels.data(), pixels.size());
}

}  // namespace detail

inline int runHelper() {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!in || in == INVALID_HANDLE_VALUE || !out || out == INVALID_HANDLE_VALUE) return 1;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    iconpipe::Parser parser;
    iconpipe::Frame frame;
    int exitCode = 0;
    for (;;) {
        const int r = parser.next(frame);
        if (r > 0) {
            iconpipe::Request request;
            if (frame.type != iconpipe::Type::Request || !iconpipe::decodeRequest(frame, request)) {
                exitCode = 1;
                break;
            }
            const std::string reply = detail::extract(request);
            if (reply.empty()) {
                exitCode = 1;
                break;
            }
            if (!detail::writeAll(out, reply.data(), reply.size())) break;  // launcher went away
            continue;
        }
        if (r < 0) {
            exitCode = 1;
            break;
        }
        char buffer[4096];
        DWORD n = 0;
        if (!ReadFile(in, buffer, sizeof buffer, &n, nullptr)) {
            const DWORD error = GetLastError();
            if (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF || error == ERROR_PIPE_NOT_CONNECTED)
                exitCode = parser.pending() ? 1 : 0;
            else
                exitCode = 1;
            break;
        }
        if (n == 0) {
            exitCode = parser.pending() ? 1 : 0;
            break;
        }
        parser.append(buffer, n);
    }
    CoFreeUnusedLibrariesEx(0, 0);
    CoUninitialize();
    return exitCode;
}

}  // namespace iconworker
