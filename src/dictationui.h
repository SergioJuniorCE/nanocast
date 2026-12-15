// Small topmost floating dictation indicator (GDI): status line, live transcript, Enter finishes, Esc cancels.
// AGPL-3.0, as Tinycast. Resources exist only while the window is open.
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include "theme.h"
#include <string>
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace dictationui {

class Panel {
public:
    using Callback = void (*)();

    Panel() = default;
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;
    ~Panel() { close(); }

    bool visible() const { return hwnd_ != nullptr; }

    void show(HINSTANCE instance, const std::wstring& status, const std::wstring& text, Callback onFinish,
              Callback onCancel) {
        status_ = status;
        text_ = text;
        onFinish_ = onFinish;
        onCancel_ = onCancel;
        if (hwnd_) {
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        POINT cursor{};
        GetCursorPos(&cursor);
        HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(monitor, &mi);
        UINT dpiX = 96, dpiY = 96;
        if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
        dpi_ = dpiX;
        auto scale = [&](int value) { return MulDiv(value, (int)dpi_, 96); };

        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = wndProc;
            wc.hInstance = instance;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = L"TinycastDictationIndicator";
            registered = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }
        if (!registered) return;

        const RECT& work = mi.rcWork;
        const int width = scale(480), height = scale(108);
        int x = work.left + (work.right - work.left - width) / 2;
        int y = work.bottom - (work.bottom - work.top) / 10 - height / 2;
        if (y < work.top) y = work.top;
        if (y + height > work.bottom) y = work.bottom - height;

        destroyResources();
        bg_ = CreateSolidBrush(theme::kBg);
        statusFont_ = CreateFontW(-scale(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                                  0, theme::uiFace());
        textFont_ = CreateFontW(-scale(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                                0, theme::uiFace());
        hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"TinycastDictationIndicator", L"Tinycast Dictation",
                                WS_POPUP, x, y, width, height, nullptr, nullptr, instance, this);
        if (!hwnd_) {
            destroyResources();
            return;
        }
        DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
        BOOL dark = TRUE;  // the same dark frame and border as the palette
        DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
        COLORREF border = theme::kBorder;
        DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof border);
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        SetFocus(hwnd_);
    }

    void update(const std::wstring& status, const std::wstring& text) {
        status_ = status;
        text_ = text;
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void close() {
        HWND hwnd = hwnd_;
        hwnd_ = nullptr;
        if (hwnd) DestroyWindow(hwnd);
        destroyResources();
        status_.clear();
        text_.clear();
        onFinish_ = nullptr;
        onCancel_ = nullptr;
    }

private:
    void destroyResources() {
        if (statusFont_) DeleteObject(statusFont_);
        if (textFont_) DeleteObject(textFont_);
        if (bg_) DeleteObject(bg_);
        statusFont_ = nullptr;
        textFont_ = nullptr;
        bg_ = nullptr;
    }

    void paint(HDC dc) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        if (bg_) FillRect(dc, &rc, bg_);
        SetBkMode(dc, TRANSPARENT);
        const int pad = MulDiv(16, (int)dpi_, 96);
        RECT statusRect{pad, pad, rc.right - pad, pad + MulDiv(22, (int)dpi_, 96)};
        if (statusFont_) SelectObject(dc, statusFont_);
        SetTextColor(dc, theme::kSub);
        DrawTextW(dc, status_.c_str(), -1, &statusRect,
                  DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        RECT textRect{pad, statusRect.bottom + MulDiv(4, (int)dpi_, 96), rc.right - pad, rc.bottom - pad};
        if (textFont_) SelectObject(dc, textFont_);
        SetTextColor(dc, theme::kText);
        DrawTextW(dc, text_.c_str(), -1, &textRect,
                  DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto* self = reinterpret_cast<Panel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (message) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            if (self) self->paint(dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_KEYDOWN:
            if (self && w == VK_RETURN) {
                if (self->onFinish_) self->onFinish_();
                return 0;
            }
            if (self && w == VK_ESCAPE) {
                if (self->onCancel_) self->onCancel_();
                return 0;
            }
            break;
        case WM_CHAR:
            return 0;  // keep Enter and Esc from beeping
        case WM_CLOSE:
            if (self && self->onCancel_) self->onCancel_();
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (self) {
                self->hwnd_ = nullptr;
                self->destroyResources();
            }
            break;
        default:
            break;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }

    HWND hwnd_ = nullptr;
    HFONT statusFont_ = nullptr, textFont_ = nullptr;
    HBRUSH bg_ = nullptr;
    std::wstring status_, text_;
    Callback onFinish_ = nullptr, onCancel_ = nullptr;
    UINT dpi_ = 96;
};

}  // namespace dictationui
