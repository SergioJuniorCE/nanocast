// Camera window: live preview from the default webcam through Media Foundation, drawn with GDI.
// Created when the Camera command runs and destroyed on close; MFStartup/MFShutdown bracket its lifetime.
// AGPL-3.0, as Tinycast. Pure logic and PNG encoding live in camera.h.
#pragma once
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#pragma warning(push, 0)
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#pragma warning(pop)
#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "camera.h"
#include "clipimage.h"
#include "theme.h"
#pragma comment(lib, "mf")
#pragma comment(lib, "mfplat")
#pragma comment(lib, "mfreadwrite")
#pragma comment(lib, "mfuuid")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace cameraui {

// Owned by the camera window; the main palette's WM_APP values end at +7.
inline constexpr UINT kMsgFrame = WM_APP + 64;
inline constexpr UINT kMsgError = WM_APP + 65;
inline constexpr const wchar_t* kWindowClass = L"TinycastCamera";
inline constexpr COLORREF kBg = theme::kBg, kStage = RGB(0, 0, 0), kText = theme::kText,
                          kSub = theme::kSub, kSel = theme::kSel, kEdge = theme::kKeyEdge;

struct State {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    HFONT font = nullptr;
    HBRUSH bg = nullptr;
    HBITMAP back = nullptr;
    int backW = 0, backH = 0;
    bool mfStarted = false;
    std::vector<IMFActivate*> devices;
    int deviceIndex = 0;
    IMFMediaSource* source = nullptr;
    IMFSourceReader* reader = nullptr;
    int streamW = 0, streamH = 0, streamStride = 0;
    std::thread worker;
    std::atomic_bool stop{false};
    std::mutex mu;
    camera::Frame pending;
    bool pendingPosted = false;
    camera::Frame display;
    camera::Status status = camera::Status::Ok;
    bool mirrored = true;
};

inline State* g = nullptr;
inline bool g_classRegistered = false;

inline int S(int v) { return MulDiv(v, (int)(g ? g->dpi : 96), 96); }

inline void releaseReader(State* st) {
    if (st->reader) st->reader->Release();
    st->reader = nullptr;
    if (st->source) st->source->Release();
    st->source = nullptr;
}

inline void stopWorker(State* st) {
    if (st->worker.joinable()) {
        st->stop.store(true);
        st->worker.join();
    }
    st->stop.store(false);
}

inline void clearPending(State* st) {
    std::lock_guard<std::mutex> lock(st->mu);
    st->pending = camera::Frame{};
    st->pendingPosted = false;
}

inline void publishFrame(State* st, HWND hwnd, camera::Frame&& frame) {
    {
        std::lock_guard<std::mutex> lock(st->mu);
        if (st->pendingPosted) return;  // UI has not drawn the last one yet
        st->pending = std::move(frame);
        st->pendingPosted = true;
    }
    if (!PostMessageW(hwnd, kMsgFrame, 0, 0)) {
        std::lock_guard<std::mutex> lock(st->mu);
        st->pendingPosted = false;
    }
}

inline bool sampleToFrame(IMFSample* sample, int width, int height, int defaultStride, camera::Frame& frame) {
    IMFMediaBuffer* buffer = nullptr;
    bool converted = false;
    if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) && buffer) {
        IMF2DBuffer* buffer2d = nullptr;
        if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(&buffer2d))) && buffer2d) {
            BYTE* top = nullptr;
            LONG pitch = 0;
            if (SUCCEEDED(buffer2d->Lock2D(&top, &pitch))) {
                converted = camera::convertToFrame(top, width, height, (int)pitch, false, frame);
                buffer2d->Unlock2D();
            }
            buffer2d->Release();
        } else {
            BYTE* data = nullptr;
            DWORD maxLen = 0, curLen = 0;
            if (SUCCEEDED(buffer->Lock(&data, &maxLen, &curLen))) {
                const int stride = defaultStride != 0 ? defaultStride : width * 4;
                const BYTE* top = data;
                if (data && stride < 0) top = data + (size_t)(height - 1) * (size_t)(-stride);
                converted = camera::convertToFrame(top, width, height, stride, false, frame);
                buffer->Unlock();
            }
        }
    }
    if (buffer) buffer->Release();
    return converted;
}

inline bool currentGeometry(IMFSourceReader* reader, int& width, int& height, int& stride) {
    width = height = stride = 0;
    IMFMediaType* current = nullptr;
    if (FAILED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &current)) || !current) return false;
    UINT64 size = 0;
    if (SUCCEEDED(current->GetUINT64(MF_MT_FRAME_SIZE, &size))) {
        width = (int)(size >> 32);
        height = (int)(size & 0xFFFFFFFF);
    }
    UINT32 defaultStride = 0;
    if (SUCCEEDED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &defaultStride))) stride = (int)defaultStride;
    current->Release();
    return width > 0 && height > 0;
}

inline void readLoop(State* st, HWND hwnd, IMFSourceReader* reader, int width, int height, int defaultStride) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    while (!st->stop.load()) {
        DWORD streamIndex = 0, flags = 0;
        LONGLONG timestamp = 0;
        IMFSample* sample = nullptr;
        HRESULT hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIndex, &flags,
                                        &timestamp, &sample);
        if (FAILED(hr)) {
            if (!st->stop.load()) PostMessageW(hwnd, kMsgError, 0, (LPARAM)hr);
            break;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (sample) sample->Release();
            break;
        }
        if (!sample) continue;
        camera::Frame frame;
        if (sampleToFrame(sample, width, height, defaultStride, frame)) publishFrame(st, hwnd, std::move(frame));
        sample->Release();
    }
    if (co == S_OK || co == S_FALSE) CoUninitialize();
}

inline void startWorker(State* st) {
    stopWorker(st);
    if (!st->reader) return;
    st->stop.store(false);
    st->worker = std::thread(readLoop, st, st->hwnd, st->reader, st->streamW, st->streamH, st->streamStride);
}

inline bool openDevice(State* st, int index) {
    releaseReader(st);
    if (index < 0 || index >= (int)st->devices.size()) {
        st->status = camera::Status::NoCamera;
        return false;
    }
    st->status = camera::Status::Ok;
    IMFMediaSource* source = nullptr;
    HRESULT hr = st->devices[(size_t)index]->ActivateObject(IID_PPV_ARGS(&source));
    if (FAILED(hr) || !source) {
        if (source) source->Release();
        st->status = camera::classify(hr);
        if (st->status == camera::Status::Ok) st->status = camera::Status::Failed;
        return false;
    }
    IMFAttributes* attrs = nullptr;
    if (SUCCEEDED(MFCreateAttributes(&attrs, 1)) && attrs) {
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    }
    IMFSourceReader* reader = nullptr;
    hr = MFCreateSourceReaderFromMediaSource(source, attrs, &reader);
    if (attrs) attrs->Release();
    if (FAILED(hr) || !reader) {
        if (reader) reader->Release();
        source->Release();
        st->status = camera::classify(hr);
        if (st->status == camera::Status::Ok) st->status = camera::Status::Failed;
        return false;
    }
    reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    reader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    IMFMediaType* type = nullptr;
    if (SUCCEEDED(MFCreateMediaType(&type)) && type) {
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
        type->Release();
    } else {
        hr = E_OUTOFMEMORY;
    }
    if (FAILED(hr)) {
        reader->Release();
        source->Release();
        st->status = camera::classify(hr);
        if (st->status == camera::Status::Ok) st->status = camera::Status::Failed;
        return false;
    }
    int width = 0, height = 0, stride = 0;
    if (!currentGeometry(reader, width, height, stride)) {
        reader->Release();
        source->Release();
        st->status = camera::Status::Failed;
        return false;
    }
    st->source = source;
    st->reader = reader;
    st->deviceIndex = index;
    st->streamW = width;
    st->streamH = height;
    st->streamStride = stride != 0 ? stride : width * 4;
    st->status = camera::Status::Ok;
    return true;
}

// Opens a second source reader on the device, asks the converter for RGB32 at the largest native
// frame size, and grabs one sample. The preview reader is already stopped when this runs.
inline bool captureStill(State* st, camera::Frame& out) {
    if (!st || st->deviceIndex < 0 || st->deviceIndex >= (int)st->devices.size()) return false;
    IMFMediaSource* source = nullptr;
    HRESULT hr = st->devices[(size_t)st->deviceIndex]->ActivateObject(IID_PPV_ARGS(&source));
    if (FAILED(hr) || !source) {
        if (source) source->Release();
        return false;
    }
    IMFAttributes* attrs = nullptr;
    if (SUCCEEDED(MFCreateAttributes(&attrs, 1)) && attrs)
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    IMFSourceReader* reader = nullptr;
    hr = MFCreateSourceReaderFromMediaSource(source, attrs, &reader);
    if (attrs) attrs->Release();
    if (FAILED(hr) || !reader) {
        if (reader) reader->Release();
        source->Release();
        return false;
    }
    reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    reader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    std::vector<camera::FrameSize> sizes;
    for (DWORD i = 0;; ++i) {
        IMFMediaType* native = nullptr;
        if (FAILED(reader->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &native)) || !native) break;
        UINT64 size = 0;
        if (SUCCEEDED(native->GetUINT64(MF_MT_FRAME_SIZE, &size))) {
            const camera::FrameSize frame{(int)(size >> 32), (int)(size & 0xFFFFFFFF)};
            const size_t bytes = frame.width > 0 && frame.height > 0 ? (size_t)frame.width * (size_t)frame.height * 4 : 0;
            if (frame.width > 0 && frame.height > 0 && frame.width <= 16384 && frame.height <= 16384 &&
                bytes <= (256u << 20))
                sizes.push_back(frame);
        }
        native->Release();
    }
    const camera::FrameSize best = camera::largestFrame(sizes);

    auto setRgb32 = [&](bool withSize) -> HRESULT {
        IMFMediaType* type = nullptr;
        if (FAILED(MFCreateMediaType(&type)) || !type) return E_OUTOFMEMORY;
        HRESULT r = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(r)) r = type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        if (SUCCEEDED(r) && withSize) {
            const UINT64 packed = ((UINT64)(UINT32)best.width << 32) | (UINT32)best.height;
            r = type->SetUINT64(MF_MT_FRAME_SIZE, packed);
        }
        if (SUCCEEDED(r)) r = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
        type->Release();
        return r;
    };
    hr = best.width > 0 ? setRgb32(true) : E_FAIL;
    if (FAILED(hr)) hr = setRgb32(false);  // driver rejected the full size: fall back to the preview size

    int width = 0, height = 0, stride = 0;
    bool captured = false;
    if (SUCCEEDED(hr) && currentGeometry(reader, width, height, stride)) {
        IMFSample* sample = nullptr;
        for (int attempt = 0; attempt < 10 && !sample; ++attempt) {
            DWORD index = 0, flags = 0;
            LONGLONG timestamp = 0;
            hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags, &timestamp, &sample);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                if (sample) {
                    sample->Release();
                    sample = nullptr;
                }
                break;
            }
            if ((flags & MF_SOURCE_READERF_STREAMTICK) && sample) {
                sample->Release();
                sample = nullptr;
            }
        }
        if (sample) {
            captured = sampleToFrame(sample, width, height, stride, out);
            sample->Release();
        }
    }
    reader->Release();
    source->Release();
    if (captured && st->mirrored) camera::mirrorFrame(out);
    return captured;
}

inline bool copyPngToClipboard(HWND owner, const std::vector<BYTE>& png) {
    std::vector<BYTE> dib;
    int width = 0, height = 0;
    const bool hasDib = clipimage::pngToDib(png.data(), png.size(), dib, width, height);
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    const UINT pngFormat = RegisterClipboardFormatW(L"PNG");
    auto put = [](UINT format, const BYTE* data, size_t len) {
        if (!format || !data || !len || len > MAXDWORD) return false;
        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, len);
        if (!mem) return false;
        if (void* p = GlobalLock(mem)) {
            memcpy(p, data, len);
            GlobalUnlock(mem);
            if (SetClipboardData(format, mem)) return true;
        }
        GlobalFree(mem);
        return false;
    };
    const bool dibOk = hasDib && put(CF_DIB, dib.data(), dib.size());
    const bool pngOk = pngFormat && put(pngFormat, png.data(), png.size());
    CloseClipboard();
    return dibOk || pngOk;
}

inline void createFonts(State* st) {
    if (st->font) DeleteObject(st->font);
    st->font = CreateFontW(-MulDiv(15, (int)st->dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                           theme::uiFace());
}

struct Layout {
    RECT stage{}, mirror{}, switchCam{}, close{}, take{};
    bool showMirror = false, showSwitch = false, showTake = false;
};

inline int textWidth(HDC dc, const wchar_t* text) {
    SIZE s{};
    GetTextExtentPoint32W(dc, text, (int)wcslen(text), &s);
    return s.cx;
}

inline Layout computeLayout(State* st) {
    Layout out;
    RECT rc{};
    if (!st->hwnd || !GetClientRect(st->hwnd, &rc)) return out;
    const int width = (int)(rc.right - rc.left), height = (int)(rc.bottom - rc.top);
    const int footerH = S(56), bh = S(32), pad = S(16), gap = S(8);
    const int stageH = (std::max)(0, height - footerH);
    out.stage = RECT{0, 0, width, stageH};
    const bool live = st->status == camera::Status::Ok && st->reader != nullptr;
    HDC dc = GetDC(st->hwnd);
    HGDIOBJ old = dc && st->font ? SelectObject(dc, st->font) : nullptr;
    auto widthOf = [&](const wchar_t* label) {
        return (dc ? textWidth(dc, label) : 60) + pad * 2;
    };
    const int top = height - footerH + (footerH - bh) / 2;
    if (live) {
        out.showMirror = out.showTake = true;
        int x = pad;
        int w = widthOf(L"Mirror");
        out.mirror = RECT{x, top, x + w, top + bh};
        x += w + gap;
        if (st->devices.size() > 1) {
            out.showSwitch = true;
            w = widthOf(L"Switch Camera");
            out.switchCam = RECT{x, top, x + w, top + bh};
            x += w + gap;
        }
        int right = width - pad;
        w = widthOf(L"Take Photo");
        out.take = RECT{right - w, top, right, top + bh};
        right -= w + gap;
        w = widthOf(L"Close");
        out.close = RECT{right - w, top, right, top + bh};
    } else {
        int right = width - pad;
        const int w = widthOf(L"Close");
        out.close = RECT{right - w, top, right, top + bh};
    }
    if (old) SelectObject(dc, old);
    if (dc) ReleaseDC(st->hwnd, dc);
    return out;
}

inline bool hit(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

inline void fillRect(HDC dc, const RECT& r, COLORREF color) {
    HGDIOBJ old = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SelectObject(dc, old);
}

inline void drawButton(HDC dc, const RECT& r, const wchar_t* label, HFONT font, bool primary) {
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, primary ? kSel : kBg);
    SetDCPenColor(dc, primary ? kSel : kEdge);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(8), S(8));
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, primary ? kText : kSub);
    RECT text = r;
    DrawTextW(dc, label, -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

inline void paint(State* st, HDC dc, const RECT& rc) {
    fillRect(dc, rc, kBg);
    Layout layout = computeLayout(st);
    fillRect(dc, layout.stage, kStage);
    const bool live = st->status == camera::Status::Ok && st->reader != nullptr;
    if (live && st->display.width > 0 && st->display.height > 0) {
        RECT fitted = camera::aspectFitRect(st->display.width, st->display.height,
                                            (int)(layout.stage.right - layout.stage.left),
                                            (int)(layout.stage.bottom - layout.stage.top));
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = st->display.width;
        bi.bmiHeader.biHeight = -st->display.height;  // negative: top-down rows
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        StretchDIBits(dc, (int)layout.stage.left + fitted.left, (int)layout.stage.top + fitted.top,
                      fitted.right - fitted.left, fitted.bottom - fitted.top, 0, 0, st->display.width,
                      st->display.height, st->display.bgra.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
    } else {
        const wchar_t* label = st->status == camera::Status::Ok ? L"Starting camera..." : camera::message(st->status);
        RECT text = layout.stage;
        InflateRect(&text, -S(32), -S(24));
        HGDIOBJ oldFont = SelectObject(dc, st->font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, kSub);
        DrawTextW(dc, label, -1, &text, DT_CENTER | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, oldFont);
    }
    if (layout.showMirror) drawButton(dc, layout.mirror, L"Mirror", st->font, st->mirrored);
    if (layout.showSwitch) drawButton(dc, layout.switchCam, L"Switch Camera", st->font, false);
    drawButton(dc, layout.close, L"Close", st->font, false);
    if (layout.showTake) drawButton(dc, layout.take, L"Take Photo", st->font, true);
}

inline void uploadBackBuffer(State* st, HDC dc, int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (st->back && st->backW == w && st->backH == h) return;
    if (st->back) DeleteObject(st->back);
    st->back = CreateCompatibleBitmap(dc, w, h);
    st->backW = w;
    st->backH = h;
}

inline void closeRequested();

// Stops the cheap preview, opens a throwaway high-resolution reader for one frame, then restores preview.
// shortcut: the still blocks the UI thread for the capture, and a driver that rejects RGB32 at the full size
// falls back to the preview resolution; move it to the worker and add a native decoder if that matters.
inline bool captureFullRes(camera::Frame& out) {
    if (!g || g->deviceIndex < 0 || g->deviceIndex >= (int)g->devices.size()) return false;
    stopWorker(g);
    clearPending(g);
    releaseReader(g);
    const bool ok = captureStill(g, out);
    if (openDevice(g, g->deviceIndex)) startWorker(g);
    if (g->hwnd) InvalidateRect(g->hwnd, nullptr, FALSE);
    return ok;
}

inline void takePhoto() {
    if (!g || g->status != camera::Status::Ok || g->display.width <= 0 || g->display.height <= 0) return;
    camera::Frame photo;
    if (!captureFullRes(photo) || photo.width <= 0 || photo.height <= 0) {
        MessageBoxW(g->hwnd, L"Couldn't take the photo.", L"Tinycast Camera", MB_ICONERROR);
        return;
    }
    std::vector<BYTE> png;
    if (!camera::encodePng(photo, png)) {
        MessageBoxW(g->hwnd, L"Couldn't take the photo.", L"Tinycast Camera", MB_ICONERROR);
        return;
    }
    SYSTEMTIME when{};
    GetLocalTime(&when);
    std::wstring path;
    const std::wstring dir = camera::picturesDir();
    const bool saved = camera::savePng(dir, when, photo, path);
    const bool copied = copyPngToClipboard(g->hwnd, png);
    std::wstring warning;
    if (!saved) warning = L"The photo could not be saved to " + (dir.empty() ? L"Pictures\\Tinycast" : dir) + L".";
    if (!copied) {
        if (!warning.empty()) warning += L"\n";
        warning += L"The photo could not be copied to the clipboard.";
    }
    if (!warning.empty()) MessageBoxW(g->hwnd, warning.c_str(), L"Tinycast Camera", MB_ICONWARNING);
    if (saved || copied) closeRequested();
}

inline void switchDevice() {
    if (!g || g->devices.size() < 2) return;
    stopWorker(g);
    clearPending(g);
    g->display = camera::Frame{};
    const int next = (g->deviceIndex + 1) % (int)g->devices.size();
    if (openDevice(g, next)) startWorker(g);
    InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline void toggleMirror() {
    if (!g) return;
    g->mirrored = !g->mirrored;
    camera::mirrorFrame(g->display);
    InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline void unregisterIfClosed() {
    if (!g && g_classRegistered) {
        UnregisterClassW(kWindowClass, GetModuleHandleW(nullptr));
        g_classRegistered = false;
    }
}

inline void closeRequested() {
    if (!g || !g->hwnd) return;
    DestroyWindow(g->hwnd);
    unregisterIfClosed();
}

inline LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        if (g) {
            RECT rc{};
            GetClientRect(h, &rc);
            if (rc.right <= 0 || rc.bottom <= 0) break;
            HDC dc = GetDC(h);
            if (dc) {
                uploadBackBuffer(g, dc, (int)rc.right, (int)rc.bottom);
                ReleaseDC(h, dc);
            }
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = (MINMAXINFO*)l;
        info->ptMinTrackSize.x = S(420);
        info->ptMinTrackSize.y = S(320);
        return 0;
    }
    case WM_DPICHANGED: {
        if (g) {
            g->dpi = HIWORD(w);
            createFonts(g);
        }
        RECT* suggested = (RECT*)l;
        if (suggested)
            SetWindowPos(h, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc{};
        GetClientRect(h, &rc);
        const int cw = (int)(rc.right - rc.left), ch = (int)(rc.bottom - rc.top);
        if (g && cw > 0 && ch > 0) {
            uploadBackBuffer(g, dc, cw, ch);
            HBITMAP fallback = g->back ? nullptr : CreateCompatibleBitmap(dc, cw, ch);
            HDC mem = CreateCompatibleDC(dc);
            HGDIOBJ old = SelectObject(mem, g->back ? g->back : fallback);
            paint(g, mem, rc);
            BitBlt(dc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteDC(mem);
            if (fallback) DeleteObject(fallback);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_KEYDOWN: {
        const UINT vk = (UINT)w;
        if (vk == VK_ESCAPE) {
            closeRequested();
            return 0;
        }
        if (vk == VK_RETURN || vk == VK_SPACE) {
            takePhoto();
            return 0;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        if (!g) return 0;
        const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        Layout layout = computeLayout(g);
        if (hit(layout.mirror, x, y)) toggleMirror();
        else if (hit(layout.switchCam, x, y)) switchDevice();
        else if (hit(layout.close, x, y)) closeRequested();
        else if (hit(layout.take, x, y)) takePhoto();
        return 0;
    }
    case kMsgFrame: {
        if (!g) return 0;
        camera::Frame next;
        {
            std::lock_guard<std::mutex> lock(g->mu);
            if (g->pendingPosted) {
                next = std::move(g->pending);
                g->pendingPosted = false;
            }
        }
        if (next.width > 0) {
            if (g->mirrored) camera::mirrorFrame(next);
            g->display = std::move(next);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case kMsgError: {
        if (!g) return 0;
        stopWorker(g);
        releaseReader(g);
        clearPending(g);
        g->display = camera::Frame{};
        g->status = camera::classify((HRESULT)l);
        if (g->status == camera::Status::Ok) g->status = camera::Status::Failed;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_CLOSE:
        closeRequested();
        return 0;
    case WM_DESTROY: {
        if (!g) return 0;
        State* st = g;
        stopWorker(st);
        releaseReader(st);
        for (IMFActivate* device : st->devices)
            if (device) device->Release();
        st->devices.clear();
        if (st->mfStarted) MFShutdown();
        if (st->back) DeleteObject(st->back);
        if (st->font) DeleteObject(st->font);
        if (st->bg) DeleteObject(st->bg);
        g = nullptr;
        delete st;
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

inline void cleanupFailedOpen(State* st) {
    releaseReader(st);
    for (IMFActivate* device : st->devices)
        if (device) device->Release();
    st->devices.clear();
    if (st->mfStarted) MFShutdown();
    if (st->bg) DeleteObject(st->bg);
    if (st->font) DeleteObject(st->font);
    if (st->back) DeleteObject(st->back);
    delete st;
}

inline void open() {
    if (g) {
        if (g->hwnd) {
            ShowWindow(g->hwnd, SW_SHOW);
            SetForegroundWindow(g->hwnd);
            SetFocus(g->hwnd);
        }
        return;
    }
    auto* st = new State;
    const HRESULT mf = MFStartup(MF_VERSION);
    if (FAILED(mf)) {
        st->status = camera::classify(mf);
        if (st->status == camera::Status::Ok) st->status = camera::Status::Failed;
    } else {
        st->mfStarted = true;
        IMFAttributes* attrs = nullptr;
        IMFActivate** raw = nullptr;
        UINT32 count = 0;
        HRESULT hr = E_FAIL;
        if (SUCCEEDED(MFCreateAttributes(&attrs, 1)) && attrs) {
            attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
            hr = MFEnumDeviceSources(attrs, &raw, &count);
        }
        if (attrs) attrs->Release();
        if (FAILED(hr)) {
            st->status = camera::classify(hr);
            if (st->status == camera::Status::Ok) st->status = camera::Status::Failed;
        } else {
            for (UINT32 i = 0; i < count; ++i) st->devices.push_back(raw[i]);
            if (raw) CoTaskMemFree(raw);
            if (st->devices.empty()) st->status = camera::Status::NoCamera;
            else openDevice(st, 0);
        }
    }
    st->bg = CreateSolidBrush(kBg);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!g_classRegistered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = st->bg;
        wc.lpszClassName = kWindowClass;
        wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
        wc.hIconSm = wc.hIcon;
        if (!RegisterClassExW(&wc)) {
            cleanupFailedOpen(st);
            return;
        }
        g_classRegistered = true;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    st->dpi = dpiX;
    createFonts(st);
    g = st;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    const DWORD style = WS_OVERLAPPEDWINDOW;
    const DWORD exStyle = WS_EX_TOPMOST;
    RECT wr{0, 0, S(560), S(371)};
    AdjustWindowRectExForDpi(&wr, style, FALSE, exStyle, dpiX);
    const int width = wr.right - wr.left, height = wr.bottom - wr.top;
    const int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    const int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2;
    st->hwnd = CreateWindowExW(exStyle, kWindowClass, L"Tinycast Camera", style, x, y, width, height, nullptr,
                               nullptr, inst, nullptr);
    if (!st->hwnd) {
        g = nullptr;
        if (g_classRegistered) {
            UnregisterClassW(kWindowClass, inst);
            g_classRegistered = false;
        }
        cleanupFailedOpen(st);
        return;
    }
    BOOL dark = TRUE;
    DwmSetWindowAttribute(st->hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    if (st->status == camera::Status::Ok && st->reader) startWorker(st);
    ShowWindow(st->hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(st->hwnd);
    SetFocus(st->hwnd);
}

}  // namespace cameraui
