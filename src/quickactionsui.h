// Floating result panel for Quick actions: shows "Working..." or the result text (scrollable) with
// Replace, Copy and Close. Created on demand and destroyed on close; resources exist only while open.
#pragma once
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <string>
#include "quickactions.h"
#include "theme.h"
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace quickactionsui {

class Panel {
public:
    using Callback = void (*)();

    Panel() = default;
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;
    ~Panel() { close(); }

    bool visible() const { return hwnd_ != nullptr; }

    void show(POINT anchor, const std::wstring& title, const std::wstring& result, bool working, Callback onReplace,
              Callback onCopy, Callback onClose) {
        HINSTANCE instance = GetModuleHandleW(nullptr);
        if (hwnd_) {
            title_ = title;
            result_ = result;
            working_ = working;
            onReplace_ = onReplace;
            onCopy_ = onCopy;
            onClose_ = onClose;
            scroll_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        title_ = title;
        result_ = result;
        working_ = working;
        onReplace_ = onReplace;
        onCopy_ = onCopy;
        onClose_ = onClose;
        scroll_ = 0;

        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = wndProc;
            wc.hInstance = instance;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = L"TinycastQuickActionPanel";
            registered = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }
        if (!registered) return;

        HMONITOR monitor = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        UINT dpiX = 96, dpiY = 96;
        if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
        dpi_ = dpiX;
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(monitor, &mi);

        bg_ = CreateSolidBrush(theme::kBg);
        titleFont_ = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                 theme::uiFace());
        textFont_ = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                theme::uiFace());
        buttonFont_ = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                  theme::uiFace());

        const RECT placed = quickactions::placePanel(anchor, SIZE{S(kPanelW), S(kPanelH)}, mi.rcWork, S(12));
        hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"TinycastQuickActionPanel", L"Tinycast",
                                WS_POPUP, placed.left, placed.top, S(kPanelW), S(kPanelH), nullptr, nullptr, instance,
                                this);
        if (!hwnd_) {
            destroyResources();
            return;
        }
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
        DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        SetFocus(hwnd_);
    }

    void setResult(const std::wstring& result) {
        working_ = false;
        result_ = result;
        scroll_ = 0;
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void close() {
        HWND hwnd = hwnd_;
        hwnd_ = nullptr;
        if (hwnd) DestroyWindow(hwnd);
        destroyResources();
        std::wstring().swap(title_);
        std::wstring().swap(result_);
        onReplace_ = nullptr;
        onCopy_ = nullptr;
        onClose_ = nullptr;
        scroll_ = 0;
        working_ = false;
    }

private:
    static constexpr int kPanelW = 440, kPanelH = 240;

    int S(int v) const { return MulDiv(v, (int)dpi_, 96); }

    void destroyResources() {
        if (titleFont_) DeleteObject(titleFont_);
        if (textFont_) DeleteObject(textFont_);
        if (buttonFont_) DeleteObject(buttonFont_);
        if (bg_) DeleteObject(bg_);
        titleFont_ = textFont_ = buttonFont_ = nullptr;
        bg_ = nullptr;
    }

    struct Layout {
        RECT header{}, body{}, replace{}, copy{}, close{}, scrollbar{};
        bool hasScrollbar = false;
    };

    int textWidth(HDC dc, const wchar_t* text) const {
        SIZE s{};
        GetTextExtentPoint32W(dc, text, (int)wcslen(text), &s);
        return s.cx;
    }

    Layout computeLayout(HDC dc) const {
        Layout out;
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        const int pad = S(14), footer = S(48), bh = S(32), gap = S(8);
        out.header = RECT{pad + S(2), pad, rc.right - pad, pad + S(20)};
        out.body = RECT{pad, out.header.bottom + S(8), rc.right - pad - S(8), rc.bottom - footer};
        const int top = rc.bottom - footer + (footer - bh) / 2;
        HGDIOBJ oldFont = dc && buttonFont_ ? SelectObject(dc, buttonFont_) : nullptr;
        const int closeW = (dc ? textWidth(dc, L"Close") : S(40)) + S(24);
        const int copyW = (dc ? textWidth(dc, L"Copy") : S(36)) + S(24);
        const int replaceW = (dc ? textWidth(dc, L"Replace") : S(56)) + S(24);
        if (oldFont) SelectObject(dc, oldFont);
        int x = rc.right - pad;
        out.close = RECT{x - closeW, top, x, top + bh};
        x -= closeW + gap;
        out.copy = RECT{x - copyW, top, x, top + bh};
        x -= copyW + gap;
        out.replace = RECT{x - replaceW, top, x, top + bh};
        out.hasScrollbar = !working_ && scrollMax(dc, out.body) > 0;
        if (out.hasScrollbar) out.scrollbar = RECT{rc.right - pad + S(2), out.body.top, rc.right - pad + S(6), out.body.bottom};
        return out;
    }

    int contentHeight(HDC dc, const RECT& body) const {
        if (working_ || result_.empty()) return 0;
        RECT calc{body.left, 0, body.right, 0};
        HGDIOBJ old = SelectObject(dc, textFont_);
        DrawTextW(dc, result_.c_str(), -1, &calc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
        SelectObject(dc, old);
        return (int)(calc.bottom - calc.top);
    }

    int scrollMax(HDC dc, const RECT& body) const {
        const int bodyH = (int)(body.bottom - body.top);
        return (std::max)(0, contentHeight(dc, body) - bodyH);
    }

    void scrollBy(int delta) {
        if (!hwnd_ || working_) return;
        HDC dc = GetDC(hwnd_);
        if (!dc) return;
        Layout layout = computeLayout(dc);
        const int maxScroll = scrollMax(dc, layout.body);
        ReleaseDC(hwnd_, dc);
        scroll_ = (std::max)(0, (std::min)(maxScroll, scroll_ + delta));
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void fill(HDC dc, const RECT& r, COLORREF color) const {
        HGDIOBJ old = SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        SelectObject(dc, old);
    }

    void drawButton(HDC dc, const RECT& r, const wchar_t* label, bool primary, bool enabled) const {
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
        SetDCBrushColor(dc, primary && enabled ? theme::kSel : theme::kBg);
        SetDCPenColor(dc, primary && enabled ? theme::kSel : theme::kBorder);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, S(8), S(8));
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        HGDIOBJ oldFont = SelectObject(dc, buttonFont_);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, !enabled ? theme::kDivider : primary ? theme::kText : theme::kSub);
        RECT text = r;
        DrawTextW(dc, label, -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, oldFont);
    }

    void paint(HDC dc) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        if (bg_) FillRect(dc, &rc, bg_);
        Layout layout = computeLayout(dc);
        SetBkMode(dc, TRANSPARENT);

        HGDIOBJ oldFont = SelectObject(dc, titleFont_);
        SetTextColor(dc, theme::kSub);
        DrawTextW(dc, title_.c_str(), -1, &layout.header,
                  DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        if (working_) {
            SelectObject(dc, textFont_);
            SetTextColor(dc, theme::kSub);
            RECT body = layout.body;
            DrawTextW(dc, L"Working...", -1, &body, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        } else if (!result_.empty()) {
            SelectObject(dc, textFont_);
            SetTextColor(dc, theme::kText);
            const int oldSave = SaveDC(dc);
            IntersectClipRect(dc, layout.body.left, layout.body.top, layout.body.right, layout.body.bottom);
            RECT textRect{layout.body.left, layout.body.top - scroll_, layout.body.right, layout.body.top - scroll_ + S(4000)};
            DrawTextW(dc, result_.c_str(), -1, &textRect, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
            RestoreDC(dc, oldSave);
            if (layout.hasScrollbar) {
                const int bodyH = (std::max)(1, (int)(layout.body.bottom - layout.body.top));
                const int total = contentHeight(dc, layout.body);
                const int thumbH = (std::max)(S(16), MulDiv(bodyH, bodyH, (std::max)(bodyH, total)));
                const int maxScroll = (std::max)(1, total - bodyH);
                const int thumbY = layout.body.top + MulDiv(bodyH - thumbH, scroll_, maxScroll);
                fill(dc, layout.scrollbar, theme::kDivider);
                fill(dc, RECT{layout.scrollbar.left, thumbY, layout.scrollbar.right, thumbY + thumbH}, theme::kSub);
            }
        }
        SelectObject(dc, oldFont);

        drawButton(dc, layout.replace, L"Replace", true, !working_);
        drawButton(dc, layout.copy, L"Copy", false, !working_);
        drawButton(dc, layout.close, L"Close", false, true);
    }

    void paintWindow() {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        if (dc) paint(dc);
        EndPaint(hwnd_, &ps);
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
        case WM_PAINT:
            if (self) self->paintWindow();
            return 0;
        case WM_KEYDOWN:
            if (self) {
                const UINT vk = (UINT)w;
                if (vk == VK_ESCAPE) {
                    if (self->onClose_) self->onClose_();
                    return 0;
                }
                if (self->working_) return 0;
                if (vk == VK_RETURN) {
                    if (self->onReplace_) self->onReplace_();
                    return 0;
                }
                if (vk == 'C' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                    if (self->onCopy_) self->onCopy_();
                    return 0;
                }
                if (vk == VK_DOWN) self->scrollBy(self->S(32));
                else if (vk == VK_UP) self->scrollBy(-self->S(32));
                else if (vk == VK_NEXT) self->scrollBy(self->S(180));
                else if (vk == VK_PRIOR) self->scrollBy(-self->S(180));
                else if (vk == VK_HOME) self->scrollBy(-1 << 24);
                else if (vk == VK_END) self->scrollBy(1 << 24);
                return 0;
            }
            break;
        case WM_CHAR:
            return 0;  // keep Enter, Ctrl+C and Esc from beeping
        case WM_MOUSEWHEEL:
            if (self) {
                const int steps = GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
                if (steps != 0) self->scrollBy(-steps * self->S(48));
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (self) {
                const int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
                HDC dc = GetDC(hwnd);
                Layout layout = dc ? self->computeLayout(dc) : Layout{};
                if (dc) ReleaseDC(hwnd, dc);
                auto hit = [&](const RECT& r) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
                if (hit(layout.close)) {
                    if (self->onClose_) self->onClose_();
                } else if (!self->working_ && hit(layout.replace)) {
                    if (self->onReplace_) self->onReplace_();
                } else if (!self->working_ && hit(layout.copy)) {
                    if (self->onCopy_) self->onCopy_();
                }
            }
            return 0;
        case WM_CLOSE:
            if (self && self->onClose_) self->onClose_();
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
    HFONT titleFont_ = nullptr, textFont_ = nullptr, buttonFont_ = nullptr;
    HBRUSH bg_ = nullptr;
    std::wstring title_, result_;
    Callback onReplace_ = nullptr, onCopy_ = nullptr, onClose_ = nullptr;
    UINT dpi_ = 96;
    int scroll_ = 0;
    bool working_ = false;
};

}  // namespace quickactionsui
