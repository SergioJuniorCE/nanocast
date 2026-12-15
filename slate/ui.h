// Shared look for the secondary windows: an anti-aliased paint canvas, custom-drawn buttons, toggles and
// segments, framed fields, keycap hotkey fields, dark combo boxes and list items. Every control stays a
// standard Win32 control, so Tab order, mnemonics and screen-reader names and states are unchanged.
// Nothing here allocates while idle: canvases and fonts live only for the paint that needs them.
// Slate header: extracted from NanoCast for Windows, licensed under the GNU AGPL-3.0 (see LICENSE).
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <cmath>
#include <string>
#include <vector>
#include "theme.h"
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "uxtheme")

namespace ui {

inline constexpr COLORREF kBg = theme::kBg, kText = theme::kText, kSub = theme::kSub, kSel = theme::kSel,
                          kSidebar = RGB(19, 19, 22), kCard = RGB(31, 31, 35), kCardEdge = RGB(41, 41, 46),
                          kField = RGB(40, 40, 45), kFieldEdge = RGB(60, 60, 67), kAccent = RGB(98, 130, 255),
                          kOnAccent = RGB(255, 255, 255), kError = RGB(255, 140, 120), kWarning = RGB(240, 190, 110);

// A static's text color, kept in its GWLP_USERDATA (statics never use it themselves).
enum Tone : LONG_PTR { kToneText = 0, kToneSub = 1, kToneError = 2, kToneWarning = 3 };
inline void setTone(HWND label, Tone tone) {
    if (!label) return;
    SetWindowLongPtrW(label, GWLP_USERDATA, tone);
    InvalidateRect(label, nullptr, TRUE);
}
inline COLORREF toneColor(LONG_PTR tone) {
    return tone == kToneSub ? kSub : tone == kToneError ? kError : tone == kToneWarning ? kWarning : kText;
}

// A toggle's grey second line, kept in the checkbox's GWLP_USERDATA; must outlive the control (a literal).
inline void setDescription(HWND toggle, const wchar_t* text) {
    if (toggle) SetWindowLongPtrW(toggle, GWLP_USERDATA, (LONG_PTR)text);
}

inline COLORREF mix(COLORREF a, COLORREF b, double t) {
    auto ch = [t](int x, int y) { return (BYTE)(x + (y - x) * t + 0.5); };
    return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)), ch(GetBValue(a), GetBValue(b)));
}

inline int scale(double v, UINT dpi) { return (int)std::lround(v * dpi / 96.0); }

// Dark title bar whose caption matches the client, rounded corners and a quiet border (Windows 11; older
// builds ignore the attributes they do not know).
inline void frame(HWND h, COLORREF caption = kBg) {
    BOOL dark = TRUE;
    DwmSetWindowAttribute(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
    DwmSetWindowAttribute(h, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof caption);
    COLORREF border = theme::kBorder;
    DwmSetWindowAttribute(h, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof border);
}

// shortcut: dark scrollbars and list headers use the undocumented DarkMode_* theme classes (a no-op where
// missing), upgrade when Windows ships a public dark common-controls theme.
inline void darkScrollbars(HWND h) {
    if (h) SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
}

// Splits a hotkey's text into keycaps: "Ctrl+Alt+Space" -> Ctrl, Alt, Space; a trailing "++" is the plus key.
inline std::vector<std::wstring> splitKeys(const std::wstring& text) {
    std::vector<std::wstring> keys;
    std::wstring part;
    for (size_t i = 0; i < text.size(); ++i) {
        wchar_t c = text[i];
        if (c == L'+' && !part.empty()) {
            keys.push_back(part);
            part.clear();
        } else if (c != L' ' || !part.empty()) {
            part += c;
        }
    }
    if (!part.empty()) keys.push_back(part);
    return keys;
}

// Double-buffered paint target with anti-aliased rounded shapes drawn straight into a DIB. GDI text and
// fills go through dc. Falls back to plain GDI on the target if the bitmap cannot be made.
class Canvas {
public:
    HDC dc = nullptr;

    Canvas(HDC target, const RECT& area, COLORREF bg) : target_(target), area_(area) {
        w_ = area.right - area.left;
        h_ = area.bottom - area.top;
        if (w_ > 0 && h_ > 0) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = w_;
            bi.bmiHeader.biHeight = -h_;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            bmp_ = CreateDIBSection(target, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (bmp_) {
                dc = CreateCompatibleDC(target);
                if (dc) {
                    bits_ = (DWORD*)bits;
                    old_ = SelectObject(dc, bmp_);
                    SetViewportOrgEx(dc, -area.left, -area.top, nullptr);
                } else {
                    DeleteObject(bmp_);
                    bmp_ = nullptr;
                }
            }
        }
        if (!dc) dc = target;
        SetBkMode(dc, TRANSPARENT);
        fill(area, bg);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    ~Canvas() {
        if (!bmp_) return;
        GdiFlush();
        SetViewportOrgEx(dc, 0, 0, nullptr);
        BitBlt(target_, area_.left, area_.top, w_, h_, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old_);
        DeleteDC(dc);
        DeleteObject(bmp_);
    }

    const RECT& area() const { return area_; }

    void fill(const RECT& r, COLORREF c) {
        SetDCBrushColor(dc, c);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    }

    // Rounded rectangle (a pill or circle when radius reaches half the short side) with an optional inner edge.
    void shape(const RECT& r, double radius, COLORREF fillColor, COLORREF edge, double edgeWidth) {
        double hx = (r.right - r.left) / 2.0, hy = (r.bottom - r.top) / 2.0;
        if (hx <= 0 || hy <= 0) return;
        radius = (std::min)(radius, (std::min)(hx, hy));
        if (!bits_) {
            HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH));
            HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN));
            SetDCBrushColor(dc, fillColor);
            SetDCPenColor(dc, edgeWidth > 0 ? edge : fillColor);
            int d = (int)(radius * 2);
            RoundRect(dc, r.left, r.top, r.right, r.bottom, d, d);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            return;
        }
        GdiFlush();
        double cx = (r.left + r.right) / 2.0, cy = (r.top + r.bottom) / 2.0;
        RECT b = clip(r);
        for (int y = b.top; y < b.bottom; ++y) {
            double qy = std::fabs(y + 0.5 - cy) - (hy - radius);
            for (int x = b.left; x < b.right; ++x) {
                double qx = std::fabs(x + 0.5 - cx) - (hx - radius);
                double ox = (std::max)(qx, 0.0), oy = (std::max)(qy, 0.0);
                double d = std::sqrt(ox * ox + oy * oy) + (std::min)((std::max)(qx, qy), 0.0) - radius;
                double a = coverage(d);
                if (a <= 0) continue;
                if (edgeWidth > 0 && edge != fillColor) {
                    blend(x, y, edge, a);
                    double inner = coverage(d + edgeWidth);
                    if (inner > 0) blend(x, y, fillColor, inner);
                } else {
                    blend(x, y, fillColor, a);
                }
            }
        }
    }

    // A round-capped stroke, for chevrons and checkmarks.
    void line(double x0, double y0, double x1, double y1, double width, COLORREF color) {
        if (!bits_) {
            HPEN pen = CreatePen(PS_SOLID, (std::max)(1, (int)width), color);
            HGDIOBJ op = SelectObject(dc, pen);
            MoveToEx(dc, (int)x0, (int)y0, nullptr);
            LineTo(dc, (int)x1, (int)y1);
            SelectObject(dc, op);
            DeleteObject(pen);
            return;
        }
        GdiFlush();
        double pad = width / 2 + 1;
        RECT r{(LONG)std::floor((std::min)(x0, x1) - pad), (LONG)std::floor((std::min)(y0, y1) - pad),
               (LONG)std::ceil((std::max)(x0, x1) + pad), (LONG)std::ceil((std::max)(y0, y1) + pad)};
        RECT b = clip(r);
        double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
        for (int y = b.top; y < b.bottom; ++y)
            for (int x = b.left; x < b.right; ++x) {
                double px = x + 0.5 - x0, py = y + 0.5 - y0;
                double t = len2 > 0 ? (std::max)(0.0, (std::min)(1.0, (px * dx + py * dy) / len2)) : 0;
                double ex = px - t * dx, ey = py - t * dy;
                double a = coverage(std::sqrt(ex * ex + ey * ey) - width / 2);
                if (a > 0) blend(x, y, color, a);
            }
    }

    void text(const wchar_t* s, int len, RECT r, COLORREF color, HFONT font, UINT format) {
        HGDIOBJ of = font ? SelectObject(dc, font) : nullptr;
        SetTextColor(dc, color);
        DrawTextW(dc, s, len, &r, format);
        if (of) SelectObject(dc, of);
    }

private:
    static double coverage(double d) { return d <= -0.5 ? 1.0 : d >= 0.5 ? 0.0 : 0.5 - d; }

    RECT clip(const RECT& r) const {
        RECT out{(std::max)(r.left, area_.left), (std::max)(r.top, area_.top), (std::min)(r.right, area_.right),
                 (std::min)(r.bottom, area_.bottom)};
        if (out.right < out.left) out.right = out.left;
        if (out.bottom < out.top) out.bottom = out.top;
        return out;
    }

    void blend(int x, int y, COLORREF c, double a) {
        DWORD& p = bits_[(size_t)(y - area_.top) * (size_t)w_ + (size_t)(x - area_.left)];
        auto ch = [a](int from, int to) { return (DWORD)(from + (to - from) * a + 0.5); };
        p = (ch((p >> 16) & 255, GetRValue(c)) << 16) | (ch((p >> 8) & 255, GetGValue(c)) << 8) |
            ch(p & 255, GetBValue(c));
    }

    HDC target_ = nullptr;
    RECT area_{};
    int w_ = 0, h_ = 0;
    HBITMAP bmp_ = nullptr;
    HGDIOBJ old_ = nullptr;
    DWORD* bits_ = nullptr;
};

inline RECT inflated(RECT r, int by) {
    InflateRect(&r, by, by);
    return r;
}

// The field look shared by text fields, keycap fields and combo boxes; focus adds an accent ring outside r.
inline void paintField(Canvas& c, const RECT& r, bool focused, bool enabled, UINT dpi) {
    double radius = scale(6, dpi);
    int ring = scale(2, dpi);
    if (focused) c.shape(inflated(r, ring), radius + ring, mix(kCard, kAccent, 0.45), 0, 0);
    COLORREF fill = enabled ? kField : mix(kField, kCard, 0.6);
    c.shape(r, radius, fill, focused ? kAccent : enabled ? kFieldEdge : mix(kFieldEdge, kCard, 0.5),
            (std::max)(1, scale(1, dpi)));
}

inline bool keyboardCues(HWND h, bool focusCue) {
    LRESULT state = SendMessageW(h, WM_QUERYUISTATE, 0, 0);
    return !(state & (focusCue ? UISF_HIDEFOCUS : UISF_HIDEACCEL));
}

inline std::wstring windowText(HWND h) {
    int len = GetWindowTextLengthW(h);
    std::wstring s(len > 0 ? (size_t)len + 1 : 1, L'\0');
    int got = GetWindowTextW(h, s.data(), (int)s.size());
    s.resize(got > 0 ? (size_t)got : 0);
    return s;
}

// A smaller sibling of a control's font, for a toggle's description; the caller deletes it.
inline HFONT smallerFont(HFONT font, double ratio) {
    LOGFONTW lf{};
    if (!font || !GetObjectW(font, sizeof lf, &lf)) return nullptr;
    lf.lfHeight = (LONG)std::lround(lf.lfHeight * ratio);
    return CreateFontIndirectW(&lf);
}

// Paints a push button, a toggle (checkbox) or a segment (radio button) into rc of hdc.
inline void paintButton(HDC hdc, const RECT& rc, HWND b, UINT itemState, COLORREF surface, UINT dpi) {
    LONG style = GetWindowLongW(b, GWL_STYLE);
    UINT type = (UINT)(style & BS_TYPEMASK);
    bool focus = (itemState & CDIS_FOCUS) && keyboardCues(b, true);
    bool hot = (itemState & CDIS_HOT) != 0, down = (itemState & CDIS_SELECTED) != 0;
    bool enabled = !(itemState & CDIS_DISABLED) && IsWindowEnabled(b);
    UINT prefix = keyboardCues(b, false) ? 0 : DT_HIDEPREFIX;
    std::wstring label = windowText(b);
    HFONT font = (HFONT)SendMessageW(b, WM_GETFONT, 0, 0);
    auto S = [dpi](double v) { return scale(v, dpi); };
    Canvas c(hdc, rc, surface);
    if (type == BS_CHECKBOX || type == BS_AUTOCHECKBOX) {
        bool on = SendMessageW(b, BM_GETCHECK, 0, 0) == BST_CHECKED;
        int tw = S(36), th = S(20), ring = S(2);
        int cy = (rc.top + rc.bottom) / 2;
        RECT track{rc.right - tw - ring - S(1), cy - th / 2, rc.right - ring - S(1), cy - th / 2 + th};
        if (focus) c.shape(inflated(track, ring + S(1)), th / 2.0 + ring + S(1), kAccent, 0, 0);
        if (focus) c.shape(inflated(track, S(1)), th / 2.0 + S(1), surface, 0, 0);
        COLORREF trackFill = on ? kAccent : kField;
        if (!enabled) trackFill = mix(trackFill, surface, 0.5);
        else if (hot) trackFill = mix(trackFill, RGB(255, 255, 255), 0.06);
        c.shape(track, th / 2.0, trackFill, on ? trackFill : kFieldEdge, on ? 0 : (std::max)(1, S(1)));
        int knob = th - S(6);
        int kx = on ? track.right - S(3) - knob : track.left + S(3);
        RECT k{kx, cy - knob / 2, kx + knob, cy - knob / 2 + knob};
        c.shape(k, knob / 2.0, on ? kOnAccent : RGB(196, 196, 204), 0, 0);
        RECT textRect{rc.left, rc.top, track.left - S(16), rc.bottom};
        auto desc = (const wchar_t*)GetWindowLongPtrW(b, GWLP_USERDATA);
        COLORREF titleColor = enabled ? kText : kSub;
        if (desc && *desc) {
            HFONT minor = smallerFont(font, 0.86);
            TEXTMETRICW tm{}, sm{};
            HGDIOBJ of = SelectObject(c.dc, font);
            GetTextMetricsW(c.dc, &tm);
            SelectObject(c.dc, minor ? minor : font);
            GetTextMetricsW(c.dc, &sm);
            SelectObject(c.dc, of);
            int gap = S(3), total = tm.tmHeight + gap + sm.tmHeight;
            RECT t = textRect;
            t.top = cy - total / 2;
            t.bottom = t.top + tm.tmHeight;
            c.text(label.c_str(), (int)label.size(), t, titleColor, font,
                   DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | prefix);
            RECT d = textRect;
            d.top = t.bottom + gap;
            d.bottom = d.top + sm.tmHeight;
            c.text(desc, -1, d, kSub, minor ? minor : font, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (minor) DeleteObject(minor);
        } else {
            c.text(label.c_str(), (int)label.size(), textRect, titleColor, font,
                   DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | prefix);
        }
        return;
    }
    double radius = S(6);
    if (type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON) {
        bool on = SendMessageW(b, BM_GETCHECK, 0, 0) == BST_CHECKED;
        RECT r = inflated(rc, -S(2));
        if (on) c.shape(r, radius, RGB(58, 58, 65), 0, 0);
        else if (hot) c.shape(r, radius, mix(surface, RGB(58, 58, 65), 0.5), 0, 0);
        if (focus) c.shape(r, radius, on ? RGB(58, 58, 65) : surface, kAccent, S(1.5));
        c.text(label.c_str(), (int)label.size(), r, on ? kText : kSub, font,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | prefix);
        return;
    }
    bool primary = type == BS_DEFPUSHBUTTON;
    COLORREF fill = primary ? kAccent : kField;
    if (!enabled) fill = mix(fill, surface, 0.55);
    else if (down) fill = mix(fill, RGB(0, 0, 0), 0.15);
    else if (hot) fill = mix(fill, RGB(255, 255, 255), primary ? 0.1 : 0.06);
    COLORREF edge = primary ? fill : enabled ? kFieldEdge : mix(kFieldEdge, surface, 0.5);
    double edgeW = (std::max)(1, S(1));
    if (focus) {
        edge = primary ? kOnAccent : kAccent;
        edgeW = S(1.5);
    }
    c.shape(rc, radius, fill, edge, edgeW);
    COLORREF textColor = !enabled ? kSub : primary ? kOnAccent : kText;
    c.text(label.c_str(), (int)label.size(), rc, textColor, font, DT_CENTER | DT_VCENTER | DT_SINGLELINE | prefix);
}

// For WM_NOTIFY: paints Button-class custom draw, otherwise returns -1 to mean "not ours".
inline LRESULT customDraw(LPARAM l, COLORREF surface, UINT dpi) {
    auto* cd = (NMCUSTOMDRAW*)l;
    if (!cd || cd->hdr.code != NM_CUSTOMDRAW) return -1;
    wchar_t cls[16]{};
    GetClassNameW(cd->hdr.hwndFrom, cls, 16);
    if (lstrcmpiW(cls, L"Button") != 0) return -1;
    if (cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    paintButton(cd->hdc, cd->rc, cd->hdr.hwndFrom, cd->uItemState, surface, dpi);
    return CDRF_SKIPDEFAULT;
}

// ---- Framed fields: an edit, list box or list view drawn inside a rounded frame its parent paints. ----

inline constexpr UINT_PTR kFieldId = 0x7466;  // subclass id

inline RECT frameOf(HWND ctl, DWORD_PTR pad) {
    RECT r{};
    GetWindowRect(ctl, &r);
    MapWindowPoints(nullptr, GetParent(ctl), (POINT*)&r, 2);
    InflateRect(&r, LOWORD(pad), HIWORD(pad));
    return r;
}

inline void invalidateFrame(HWND ctl, DWORD_PTR pad) {
    RECT r = inflated(frameOf(ctl, pad), (int)LOWORD(pad) / 2 + 2);  // the focus ring sits outside the frame
    InvalidateRect(GetParent(ctl), &r, FALSE);
}

inline LRESULT CALLBACK fieldProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR pad) {
    switch (m) {
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case WM_SHOWWINDOW:
    case WM_WINDOWPOSCHANGING:
        invalidateFrame(h, pad);
        break;
    case WM_WINDOWPOSCHANGED: {
        LRESULT r = DefSubclassProc(h, m, w, l);
        invalidateFrame(h, pad);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, fieldProc, kFieldId);
        break;
    default:
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

inline void field(HWND ctl) {
    if (ctl) SetWindowSubclass(ctl, fieldProc, kFieldId, 0);
}

inline int lineHeight(HWND ctl) {
    HDC dc = GetDC(ctl);
    if (!dc) return 16;
    HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(ctl, WM_GETFONT, 0, 0));
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, of);
    ReleaseDC(ctl, dc);
    return tm.tmHeight;
}

// Places a framed field so its frame fills r; padY < 0 centers one line of text vertically.
inline void placeField(HWND ctl, const RECT& r, int padX, int padY = -1) {
    if (!ctl) return;
    if (padY < 0) padY = (std::max)(0, (int)(r.bottom - r.top - lineHeight(ctl)) / 2);
    SetWindowSubclass(ctl, fieldProc, kFieldId, MAKELONG(padX, padY));
    MoveWindow(ctl, r.left + padX, r.top + padY, (std::max)(0, (int)(r.right - r.left) - padX * 2),
               (std::max)(0, (int)(r.bottom - r.top) - padY * 2), TRUE);
}

// Frames every visible framed field among parent's children; call from the parent's WM_PAINT.
inline void paintFields(Canvas& c, HWND parent, UINT dpi) {
    HWND focus = GetFocus();
    for (HWND ch = GetWindow(parent, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT)) {
        DWORD_PTR pad = 0;
        if (!IsWindowVisible(ch) || !GetWindowSubclass(ch, fieldProc, kFieldId, &pad)) continue;
        paintField(c, frameOf(ch, pad), focus == ch || IsChild(ch, focus), IsWindowEnabled(ch) != FALSE, dpi);
    }
}

// ---- Self-painted fields: keycap hotkey fields and combo boxes fill their whole window, ring included. ----

inline constexpr UINT_PTR kKeycapId = 0x746b, kComboId = 0x7463;

// refdata packs the surface color (low 32 bits) and the window's DPI (high 32 bits).
static_assert(sizeof(DWORD_PTR) == 8, "refdata packing needs a 64-bit build");
inline DWORD_PTR packSurface(COLORREF surface, UINT dpi) { return (DWORD_PTR)surface | ((DWORD_PTR)dpi << 32); }
inline COLORREF surfaceOf(DWORD_PTR ref) { return (COLORREF)(ref & 0xFFFFFFFF); }
inline UINT dpiOf(DWORD_PTR ref) { return (UINT)(ref >> 32) ? (UINT)(ref >> 32) : 96; }

inline void paintKeycaps(HWND h, HDC hdc, DWORD_PTR ref) {
    RECT rc{};
    GetClientRect(h, &rc);
    UINT dpi = dpiOf(ref);
    int ring = scale(2, dpi);
    Canvas c(hdc, rc, surfaceOf(ref));
    RECT f = inflated(rc, -ring);
    paintField(c, f, GetFocus() == h, IsWindowEnabled(h) != FALSE, dpi);
    HFONT font = (HFONT)SendMessageW(h, WM_GETFONT, 0, 0);
    std::wstring text = windowText(h);
    int pad = scale(6, dpi);
    if (text.empty()) {
        wchar_t cue[128]{};
        SendMessageW(h, EM_GETCUEBANNER, (WPARAM)cue, 128);
        RECT t{f.left + scale(10, dpi), f.top, f.right - pad, f.bottom};
        c.text(cue, -1, t, kSub, font, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        return;
    }
    HFONT minor = smallerFont(font, 0.9);
    HGDIOBJ of = SelectObject(c.dc, minor ? minor : font);
    int x = f.left + pad, capH = (f.bottom - f.top) - pad * 2 + scale(2, dpi);
    int top = (f.top + f.bottom - capH) / 2;
    for (const std::wstring& key : splitKeys(text)) {
        SIZE sz{};
        GetTextExtentPoint32W(c.dc, key.c_str(), (int)key.size(), &sz);
        int capW = (std::max)((int)sz.cx + scale(14, dpi), capH);
        if (x + capW > f.right - pad) break;
        RECT cap{x, top, x + capW, top + capH};
        c.shape(cap, scale(5, dpi), theme::kKeyBg, theme::kKeyEdge, (std::max)(1, scale(1, dpi)));
        c.text(key.c_str(), (int)key.size(), cap, kText, minor ? minor : font,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        x += capW + scale(4, dpi);
    }
    SelectObject(c.dc, of);
    if (minor) DeleteObject(minor);
}

// A read-only-looking edit that shows its text as keycaps; typing is left to the owner's own subclass.
inline LRESULT CALLBACK keycapProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        paintKeycaps(h, dc, ref);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFOCUS: {
        LRESULT r = DefSubclassProc(h, m, w, l);
        DestroyCaret();  // the keycaps are the whole display; a caret would only flicker over them
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case WM_SETTEXT:
    case EM_SETSEL: {
        LRESULT r = DefSubclassProc(h, m, w, l);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_GETDLGCODE:
        return DefSubclassProc(h, m, w, l) & ~DLGC_HASSETSEL;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
        SetFocus(h);
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
    case WM_CONTEXTMENU:
        return 0;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, keycapProc, kKeycapId);
        break;
    default:
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

inline void keycapField(HWND edit, COLORREF surface) {
    if (edit) SetWindowSubclass(edit, keycapProc, kKeycapId, packSurface(surface, 96));
}

// Sizes a keycap field so its whole window is the field r plus its focus ring.
inline void placeKeycap(HWND h, const RECT& r, UINT dpi) {
    DWORD_PTR ref = 0;
    if (!h || !GetWindowSubclass(h, keycapProc, kKeycapId, &ref)) return;
    SetWindowSubclass(h, keycapProc, kKeycapId, packSurface(surfaceOf(ref), dpi));
    int ring = scale(2, dpi);
    MoveWindow(h, r.left - ring, r.top - ring, (int)(r.right - r.left) + ring * 2, (int)(r.bottom - r.top) + ring * 2,
               TRUE);
}

inline void paintCombo(HWND h, HDC hdc, DWORD_PTR ref) {
    RECT rc{};
    GetClientRect(h, &rc);
    UINT dpi = dpiOf(ref);
    int ring = scale(2, dpi);
    Canvas c(hdc, rc, surfaceOf(ref));
    RECT f = inflated(rc, -ring);
    HWND focus = GetFocus();
    bool enabled = IsWindowEnabled(h) != FALSE;
    paintField(c, f, focus == h || IsChild(h, focus), enabled, dpi);
    COMBOBOXINFO info{sizeof info};
    GetComboBoxInfo(h, &info);
    if (!info.hwndItem || info.hwndItem == h) {
        int sel = (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
        std::wstring text;
        if (sel >= 0) {
            LRESULT len = SendMessageW(h, CB_GETLBTEXTLEN, (WPARAM)sel, 0);
            if (len > 0) {
                text.resize((size_t)len + 1);
                SendMessageW(h, CB_GETLBTEXT, (WPARAM)sel, (LPARAM)text.data());
                text.resize((size_t)len);
            }
        }
        RECT t{f.left + scale(10, dpi), f.top, f.right - scale(30, dpi), f.bottom};
        c.text(text.c_str(), (int)text.size(), t, enabled ? kText : kSub, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0),
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    double cx = f.right - scale(16, dpi), cy = (f.top + f.bottom) / 2.0, s = scale(4, dpi);
    c.line(cx - s, cy - s / 2, cx, cy + s / 2, scale(1.5, dpi), kSub);
    c.line(cx, cy + s / 2, cx + s, cy - s / 2, scale(1.5, dpi), kSub);
}

// Keeps an editable combo's own edit inset like a framed field's text.
inline void placeComboEdit(HWND h, DWORD_PTR ref) {
    COMBOBOXINFO info{sizeof info};
    // A drop-down list reports itself as its item window; only the editable kind has a separate edit.
    if (!GetComboBoxInfo(h, &info) || !info.hwndItem || info.hwndItem == h) return;
    RECT rc{};
    GetClientRect(h, &rc);
    UINT dpi = dpiOf(ref);
    int lh = lineHeight(info.hwndItem);
    int x = scale(12, dpi);
    MoveWindow(info.hwndItem, x, (rc.bottom - lh) / 2, (std::max)(0, (int)rc.right - x - scale(32, dpi)), lh, TRUE);
}

inline LRESULT CALLBACK comboProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        paintCombo(h, dc, ref);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case CB_SETCURSEL: {
        LRESULT r = DefSubclassProc(h, m, w, l);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_SIZE:
    case CB_SETITEMHEIGHT:
    case WM_SETFONT: {
        LRESULT r = DefSubclassProc(h, m, w, l);
        placeComboEdit(h, ref);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_COMMAND:
        // The editable kind's edit has the focus, so its focus changes repaint our ring.
        if (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS) InvalidateRect(h, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, comboProc, kComboId);
        break;
    default:
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

// Create the combo with CBS_OWNERDRAWFIXED | CBS_HASSTRINGS: only then does it honor a taller selection field,
// and its dropped items paint dark through WM_DRAWITEM. The strings keep it readable to screen readers.
inline void combo(HWND h, COLORREF surface) {
    if (!h) return;
    SetWindowSubclass(h, comboProc, kComboId, packSurface(surface, 96));
    COMBOBOXINFO info{sizeof info};
    if (GetComboBoxInfo(h, &info)) darkScrollbars(info.hwndList);
}

// Sizes a combo so its whole window is the field r plus its ring; the dropped list gets listH below it.
inline void placeCombo(HWND h, const RECT& r, UINT dpi, int listH) {
    DWORD_PTR ref = 0;
    if (!h || !GetWindowSubclass(h, comboProc, kComboId, &ref)) return;
    SetWindowSubclass(h, comboProc, kComboId, packSurface(surfaceOf(ref), dpi));
    int ring = scale(2, dpi);
    int want = (int)(r.bottom - r.top) + ring * 2;
    for (int pass = 0; pass < 2; ++pass) {  // the selection height excludes borders whose size varies by theme
        RECT wr{};
        GetWindowRect(h, &wr);
        int item = (int)SendMessageW(h, CB_GETITEMHEIGHT, (WPARAM)-1, 0);
        int delta = want - (int)(wr.bottom - wr.top);
        if (delta == 0) break;
        SendMessageW(h, CB_SETITEMHEIGHT, (WPARAM)-1, item + delta);
    }
    SendMessageW(h, CB_SETITEMHEIGHT, 0, scale(30, dpi));
    MoveWindow(h, r.left - ring, r.top - ring, (int)(r.right - r.left) + ring * 2, want + listH, TRUE);
}

// ---- Report list views: field-colored rows and a header drawn here, since the dark header theme ----
// ---- keeps dark text unless the undocumented app-wide dark mode is switched on.                  ----

inline constexpr UINT_PTR kListViewId = 0x746c;

inline LRESULT CALLBACK listViewProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_NOTIFY) {
        auto* cd = (NMCUSTOMDRAW*)l;
        if (cd->hdr.hwndFrom == ListView_GetHeader(h) && cd->hdr.code == NM_CUSTOMDRAW) {
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                wchar_t text[128]{};
                HDITEMW item{};
                item.mask = HDI_TEXT;
                item.pszText = text;
                item.cchTextMax = 128;
                Header_GetItem(cd->hdr.hwndFrom, (int)cd->dwItemSpec, &item);
                RECT r = cd->rc;
                SetDCBrushColor(cd->hdc, kField);
                FillRect(cd->hdc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
                SetDCBrushColor(cd->hdc, kFieldEdge);
                RECT rule{r.left, r.bottom - 1, r.right, r.bottom};
                FillRect(cd->hdc, &rule, (HBRUSH)GetStockObject(DC_BRUSH));
                r.left += (int)SendMessageW(h, LVM_GETSTRINGWIDTHW, 0, (LPARAM)L"  ") / 2 + 4;
                SetBkMode(cd->hdc, TRANSPARENT);
                SetTextColor(cd->hdc, kSub);
                DrawTextW(cd->hdc, text, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                return CDRF_SKIPDEFAULT;
            }
        }
    } else if (m == WM_NCDESTROY) {
        RemoveWindowSubclass(h, listViewProc, kListViewId);
    }
    return DefSubclassProc(h, m, w, l);
}

inline void darkListView(HWND lv) {
    if (!lv) return;
    ListView_SetBkColor(lv, kField);
    ListView_SetTextBkColor(lv, kField);
    ListView_SetTextColor(lv, kText);
    SetWindowTheme(lv, L"DarkMode_ItemsView", nullptr);  // dark selection and scrollbars, no column rules
    HWND header = ListView_GetHeader(lv);
    SetWindowTheme(header, L"DarkMode_ItemsView", nullptr);
    SetWindowSubclass(lv, listViewProc, kListViewId, 0);
}

// ---- Owner-drawn list boxes and combo lists (with HASSTRINGS): rounded selection, optional icon glyph. ----

inline void paintListItem(const DRAWITEMSTRUCT* di, COLORREF surface, UINT dpi, HFONT iconFont = nullptr,
                          const wchar_t* icon = nullptr) {
    if (!di) return;
    bool isCombo = di->CtlType == ODT_COMBOBOX;
    if (isCombo && (di->itemState & ODS_COMBOBOXEDIT)) {
        InvalidateRect(di->hwndItem, nullptr, FALSE);  // the selection field is comboProc's to paint
        return;
    }
    Canvas c(di->hDC, di->rcItem, surface);
    if (di->itemID == (UINT)-1) return;  // an empty list asking for its focus rectangle
    bool sel = (di->itemState & ODS_SELECTED) != 0;
    bool focus = (di->itemState & ODS_FOCUS) && !(di->itemState & ODS_NOFOCUSRECT) && GetFocus() == di->hwndItem;
    RECT r = di->rcItem;
    InflateRect(&r, -scale(6, dpi), -scale(1, dpi));
    if (sel) c.shape(r, scale(6, dpi), kSel, focus ? kAccent : kSel, focus ? scale(1.5, dpi) : 0);
    else if (focus) c.shape(r, scale(6, dpi), surface, kAccent, scale(1.5, dpi));
    LRESULT len = SendMessageW(di->hwndItem, isCombo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN, di->itemID, 0);
    std::wstring text(len > 0 ? (size_t)len + 1 : 1, L'\0');
    if (len > 0) SendMessageW(di->hwndItem, isCombo ? CB_GETLBTEXT : LB_GETTEXT, di->itemID, (LPARAM)text.data());
    text.resize(len > 0 ? (size_t)len : 0);
    HFONT font = (HFONT)SendMessageW(di->hwndItem, WM_GETFONT, 0, 0);
    RECT t{r.left + scale(10, dpi), r.top, r.right - scale(8, dpi), r.bottom};
    if (icon && iconFont) {
        RECT ir{t.left, r.top, t.left + scale(18, dpi), r.bottom};
        c.text(icon, -1, ir, sel ? kText : kSub, iconFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        t.left = ir.right + scale(10, dpi);
    }
    c.text(text.c_str(), (int)text.size(), t, sel ? kText : mix(kText, kSub, 0.35), font,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
}

// ---- The shared window-procedure tail for windows whose controls sit on one surface color. ----

// Colors statics by tone and fields as fields, custom-draws buttons, paints owner-drawn list items, and
// paints the surface plus every framed field. Returns true when it handled m (result in out).
inline bool handle(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT& out, UINT dpi, COLORREF surface = kBg) {
    switch (m) {
    case WM_NOTIFY: {
        LRESULT r = customDraw(l, surface, dpi);
        if (r == -1) return false;
        out = r;
        return true;
    }
    case WM_DRAWITEM: {
        auto* di = (DRAWITEMSTRUCT*)l;
        if (!di || (di->CtlType != ODT_LISTBOX && di->CtlType != ODT_COMBOBOX)) return false;
        paintListItem(di, di->CtlType == ODT_COMBOBOX ? kField : surface, dpi);
        out = TRUE;
        return true;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        HWND ctl = (HWND)l;
        DWORD_PTR pad = 0;
        // Disabled and read-only edits ask with CTLCOLORSTATIC; they still sit in a field.
        bool inField = GetWindowSubclass(ctl, fieldProc, kFieldId, &pad) ||
                       GetWindowSubclass(GetParent(ctl), comboProc, kComboId, &pad);  // an editable combo's edit
        COLORREF bg = inField ? mix(kField, kCard, 0.6) : surface;
        SetTextColor(dc, inField ? kSub : toneColor(GetWindowLongPtrW(ctl, GWLP_USERDATA)));
        SetBkColor(dc, bg);
        SetDCBrushColor(dc, bg);
        out = (LRESULT)GetStockObject(DC_BRUSH);
        return true;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)w;
        SetTextColor(dc, kText);
        SetBkColor(dc, kField);
        SetDCBrushColor(dc, kField);
        out = (LRESULT)GetStockObject(DC_BRUSH);
        return true;
    }
    case WM_CTLCOLORBTN: {
        SetDCBrushColor((HDC)w, surface);
        out = (LRESULT)GetStockObject(DC_BRUSH);
        return true;
    }
    case WM_ERASEBKGND:
        out = 1;
        return true;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        {
            Canvas c(dc, ps.rcPaint, surface);
            paintFields(c, h, dpi);
        }
        EndPaint(h, &ps);
        out = 0;
        return true;
    }
    default:
        return false;
    }
}

// Enter on a focused push button presses it, as in a dialog; IsDialogMessage alone would press the default.
inline bool enterPressesFocusedButton(const MSG* msg) {
    if (msg->message != WM_KEYDOWN || msg->wParam != VK_RETURN) return false;
    HWND focus = GetFocus();
    wchar_t cls[16]{};
    if (!focus || !GetClassNameW(focus, cls, 16) || lstrcmpiW(cls, L"Button") != 0) return false;
    UINT type = (UINT)(GetWindowLongW(focus, GWL_STYLE) & BS_TYPEMASK);
    if (type != BS_PUSHBUTTON && type != BS_DEFPUSHBUTTON) return false;
    SendMessageW(focus, BM_CLICK, 0, 0);
    return true;
}

}  // namespace ui
