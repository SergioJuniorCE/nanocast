// The Ctrl+K actions popover, after Raycast's: the row's name, grouped actions with icons and keycaps, and a
// search field that filters them. A modal loop like TrackPopupMenu's: the palette keeps activation and focus,
// so its keys are read off the queue here. Fonts and the window live only while the menu is open.
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <string>
#include <vector>
#include "match.h"
#include "theme.h"
#pragma comment(lib, "dwmapi")

namespace actionmenu {

struct Entry {
    wchar_t glyph;         // from theme::iconFace()
    const wchar_t* label;  // '&' marks are hidden and not searched
    const wchar_t* keys;   // keycaps separated by spaces, an icon-font glyph allowed; nullptr for none
    int group;             // a divider separates neighbours of different groups
};

// 96-dpi sizes, measured from Raycast for Windows.
constexpr int kWidth = 350, kMaxHeight = 420, kHeader = 30, kRow = 32, kDivider = 9, kListPad = 6, kSearch = 40,
              kInset = 16, kLabel = 44, kKey = 20, kGap = 8;
inline constexpr COLORREF kBg = RGB(44, 44, 48), kSel = RGB(62, 62, 67), kLine = RGB(60, 60, 65);

inline int S(int v, UINT dpi) { return MulDiv(v, (int)dpi, 96); }

inline std::wstring plain(const wchar_t* label) {
    std::wstring out;
    for (const wchar_t* p = label; p && *p; ++p) {
        if (*p == L'&') {
            if (p[1] != L'&') continue;
            ++p;  // "&&" is a literal ampersand
        }
        out += *p;
    }
    return out;
}

// Indices of the entries that match the query, in their own order so groups stay together.
inline std::vector<int> filter(const std::vector<Entry>& entries, const std::wstring& query) {
    std::vector<int> out;
    match::SearchText q = match::text(query);
    for (int i = 0; i < (int)entries.size(); ++i) {
        if (q.units.empty()) {
            out.push_back(i);
            continue;
        }
        auto o = match::match(q, match::text(plain(entries[(size_t)i].label)));
        if (o && match::accepts(*o, (int)q.units.size())) out.push_back(i);
    }
    return out;
}

// Row tops relative to the list's top, in pixels; an empty list keeps one row for "No actions".
struct Layout {
    std::vector<int> tops;
    int content = 0;
};

inline Layout layout(const std::vector<Entry>& entries, const std::vector<int>& shown, UINT dpi) {
    Layout l;
    for (size_t i = 0; i < shown.size(); ++i) {
        if (i && entries[(size_t)shown[i]].group != entries[(size_t)shown[i - 1]].group) l.content += S(kDivider, dpi);
        l.tops.push_back(l.content);
        l.content += S(kRow, dpi);
    }
    if (shown.empty()) l.content = S(kRow, dpi);
    return l;
}

inline int chrome(UINT dpi) { return S(kHeader, dpi) + S(kListPad, dpi) + 1 + S(kSearch, dpi); }

inline int height(int content, int maxHeight, UINT dpi) {
    int h = chrome(dpi) + content;
    return h < maxHeight ? h : maxHeight;
}

// The smallest scroll that shows the row from `top` to `top + row` in a list `view` pixels tall.
inline int scrollFor(int scroll, int top, int row, int view) {
    if (top + row > scroll + view) scroll = top + row - view;
    if (top < scroll) scroll = top;
    return scroll < 0 ? 0 : scroll;
}

struct State {
    const std::vector<Entry>* entries;
    const wchar_t* title;
    UINT dpi;
    POINT anchor;  // the popover's bottom-right corner, in screen pixels
    int maxHeight;
    bool drawBorder;  // DWM could not draw it (before Windows 11)
    HFONT header, row, key, icon, keyIcon;
    std::wstring query;
    std::vector<int> shown;
    Layout lay;
    int sel = 0, scroll = 0, chosen = -1;
    bool done = false;
    POINT cursor{};

    int listHeight(HWND w) const {
        RECT rc;
        GetClientRect(w, &rc);
        return rc.bottom - chrome(dpi);
    }

    void reveal(HWND w) {
        if (sel >= 0) scroll = scrollFor(scroll, lay.tops[(size_t)sel], S(kRow, dpi), listHeight(w));
        InvalidateRect(w, nullptr, FALSE);
    }

    void refilter(HWND w) {
        shown = filter(*entries, query);
        lay = layout(*entries, shown, dpi);
        sel = shown.empty() ? -1 : 0;
        scroll = 0;
        int h = height(lay.content, maxHeight, dpi), width = S(kWidth, dpi);
        SetWindowPos(w, nullptr, anchor.x - width, anchor.y - h, width, h, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(w, nullptr, FALSE);
    }

    void move(HWND w, int by) {
        if (shown.empty()) return;
        int n = (int)shown.size();
        sel = ((sel + by) % n + n) % n;
        reveal(w);
    }

    int hit(HWND w, int y) const {
        int top = S(kHeader, dpi);
        if (y < top || y >= top + listHeight(w)) return -1;
        y += scroll - top;
        for (size_t i = 0; i < lay.tops.size(); ++i)
            if (y >= lay.tops[i] && y < lay.tops[i] + S(kRow, dpi)) return (int)i;
        return -1;
    }
};

// Space-separated keycaps, right-aligned at `right`; returns the left edge of the first.
inline int keycaps(HDC dc, const State& s, const wchar_t* keys, int right, int midY, COLORREF rowBg) {
    std::vector<std::wstring> caps;
    for (const wchar_t* p = keys; p && *p;) {
        const wchar_t* e = p;
        while (*e && *e != L' ') ++e;
        caps.emplace_back(p, e);
        p = *e ? e + 1 : e;
    }
    int h = S(kKey, s.dpi), pad = S(6, s.dpi);
    for (size_t i = caps.size(); i-- > 0;) {
        bool glyph = caps[i].size() == 1 && caps[i][0] >= 0xE000 && caps[i][0] <= 0xF8FF;
        SelectObject(dc, glyph ? s.keyIcon : s.key);
        SIZE sz{};
        GetTextExtentPoint32W(dc, caps[i].c_str(), (int)caps[i].size(), &sz);
        int w = sz.cx + 2 * pad > h ? sz.cx + 2 * pad : h;
        RECT r{right - w, midY - h / 2, right, midY - h / 2 + h};
        COLORREF fill = theme::mix(theme::kText, rowBg, 10);
        theme::roundRect(dc, r, S(8, s.dpi), fill, fill);
        SetTextColor(dc, theme::kSub);
        DrawTextW(dc, caps[i].c_str(), (int)caps[i].size(), &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        right = r.left - S(4, s.dpi);
    }
    return right + S(4, s.dpi);
}

inline void paint(HWND w, State& s) {
    PAINTSTRUCT ps;
    HDC target = BeginPaint(w, &ps);
    RECT rc;
    GetClientRect(w, &rc);
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = SelectObject(dc, s.header);
    UINT dpi = s.dpi;
    auto fill = [&](RECT r, COLORREF c) {
        SetDCBrushColor(dc, c);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    };
    fill(rc, kBg);
    SetBkMode(dc, TRANSPARENT);

    SetTextColor(dc, theme::kSub);
    RECT head{S(kInset, dpi), 0, rc.right - S(kInset, dpi), S(kHeader, dpi)};
    DrawTextW(dc, s.title ? s.title : L"Actions", -1, &head,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);

    int listTop = S(kHeader, dpi), listBottom = listTop + s.listHeight(w), rowH = S(kRow, dpi);
    int save = SaveDC(dc);
    IntersectClipRect(dc, 0, listTop, rc.right, listBottom);
    for (size_t i = 0; i < s.shown.size(); ++i) {
        const Entry& e = (*s.entries)[(size_t)s.shown[i]];
        int y = listTop + s.lay.tops[i] - s.scroll;
        if (y >= listBottom || y + rowH <= listTop) continue;
        if (i && e.group != (*s.entries)[(size_t)s.shown[i - 1]].group) {
            int line = y - (S(kDivider, dpi) + 1) / 2;
            fill({0, line, rc.right, line + 1}, kLine);
        }
        bool selected = (int)i == s.sel;
        if (selected)  // RoundRect takes the corner's diameter: a 6 px radius
            theme::roundRect(dc, {S(6, dpi), y, rc.right - S(6, dpi), y + rowH}, S(12, dpi), kSel, kSel);
        SelectObject(dc, s.icon);
        SetTextColor(dc, theme::kText);
        RECT icon{S(kInset, dpi), y, S(kInset + 16, dpi), y + rowH};
        DrawTextW(dc, &e.glyph, 1, &icon, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        int capsLeft = keycaps(dc, s, e.keys, rc.right - S(14, dpi), y + rowH / 2, selected ? kSel : kBg);
        SelectObject(dc, s.row);
        SetTextColor(dc, theme::kText);
        RECT text{S(kLabel, dpi), y, capsLeft - S(kGap, dpi), y + rowH};
        DrawTextW(dc, e.label, -1, &text, DT_SINGLELINE | DT_VCENTER | DT_HIDEPREFIX | DT_END_ELLIPSIS);
    }
    if (s.shown.empty()) {
        SelectObject(dc, s.row);
        SetTextColor(dc, theme::kSub);
        RECT none{S(kInset, dpi), listTop, rc.right - S(kInset, dpi), listTop + rowH};
        DrawTextW(dc, L"No actions", -1, &none, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    }
    RestoreDC(dc, save);

    int searchTop = rc.bottom - S(kSearch, dpi);
    fill({0, searchTop - 1, rc.right, searchTop}, kLine);
    SelectObject(dc, s.row);
    RECT field{S(kInset, dpi), searchTop, rc.right - S(kInset, dpi), rc.bottom};
    SIZE typed{};
    if (s.query.empty()) {
        SetTextColor(dc, theme::kFaint);
        DrawTextW(dc, L"Search for actions...", -1, &field, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    } else {
        SetTextColor(dc, theme::kText);
        DrawTextW(dc, s.query.c_str(), (int)s.query.size(), &field,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        GetTextExtentPoint32W(dc, s.query.c_str(), (int)s.query.size(), &typed);
    }
    // shortcut: a steady caret, not the system one, which belongs to the palette's focused edit box
    int caretX = field.left + (typed.cx < field.right - field.left ? typed.cx : field.right - field.left);
    int mid = searchTop + S(kSearch, dpi) / 2;
    fill({caretX, mid - S(8, dpi), caretX + 1, mid + S(8, dpi)}, theme::kText);

    if (s.drawBorder) {
        SetDCBrushColor(dc, kLine);
        FrameRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(w, &ps);
}

inline LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
    auto* s = (State*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (!s) return DefWindowProcW(w, m, wp, lp);
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(w, *s); return 0;
    case WM_MOUSEMOVE: {
        POINT at;  // the window appearing under a resting pointer sends a move too; only a real one selects
        GetCursorPos(&at);
        if (at.x == s->cursor.x && at.y == s->cursor.y) return 0;
        s->cursor = at;
        int i = s->hit(w, (short)HIWORD(lp));
        if (i >= 0 && i != s->sel) {
            s->sel = i;
            InvalidateRect(w, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        int i = s->hit(w, (short)HIWORD(lp));
        if (i >= 0) {
            s->chosen = s->shown[(size_t)i];
            s->done = true;
        }
        return 0;
    }
    }
    return DefWindowProcW(w, m, wp, lp);
}

// Keys reach the palette's focused edit box; the menu takes them first. True when the message was used.
inline bool key(HWND w, State& s, const MSG& m) {
    switch (m.message) {
    case WM_KEYDOWN:
        switch (m.wParam) {
        case VK_ESCAPE: s.done = true; break;
        case VK_UP: s.move(w, -1); break;
        case VK_DOWN: s.move(w, 1); break;
        case VK_RETURN:
            if (s.sel >= 0) s.chosen = s.shown[(size_t)s.sel];
            s.done = true;
            break;
        case VK_BACK:
            if (!s.query.empty()) {
                s.query.pop_back();
                s.refilter(w);
            }
            break;
        case 'K':
            if (GetKeyState(VK_CONTROL) < 0) s.done = true;
            else TranslateMessage(&m);
            break;
        default: TranslateMessage(&m);
        }
        return true;
    case WM_SYSKEYDOWN: s.done = true; return true;  // Alt dismisses, as it does a menu
    case WM_CHAR:
        if (m.wParam >= L' ' && m.wParam != 0x7F) {
            s.query += (wchar_t)m.wParam;
            s.refilter(w);
        }
        return true;
    case WM_KEYUP:
    case WM_SYSKEYUP:
    case WM_SYSCHAR: return true;
    case WM_MOUSEWHEEL: s.move(w, GET_WHEEL_DELTA_WPARAM(m.wParam) > 0 ? -1 : 1); return true;
    }
    return false;
}

// Shows the menu with its bottom-right corner at `anchor` (screen pixels) and returns the chosen entry, or -1.
inline int show(HWND owner, POINT anchor, const wchar_t* title, const std::vector<Entry>& entries) {
    if (entries.empty()) return -1;
    static const ATOM cls = [] {
        WNDCLASSW wc{};
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"NanoCastActions";
        return RegisterClassW(&wc);
    }();
    if (!cls) return -1;

    UINT dpi = GetDpiForWindow(owner);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &mi);
    int room = anchor.y - mi.rcWork.top;
    State s{&entries, title, dpi, anchor, room < S(kMaxHeight, dpi) ? room : S(kMaxHeight, dpi), false,
            theme::font(S(12, dpi)), theme::font(S(14, dpi)), theme::font(S(12, dpi)), theme::iconFont(S(16, dpi)),
            theme::iconFont(S(12, dpi))};
    GetCursorPos(&s.cursor);
    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"NanoCastActions", L"", WS_POPUP,
                             0, 0, 0, 0, owner, nullptr, GetModuleHandleW(nullptr), &s);
    if (w) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
        DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;  // Windows 11's 8 px; Raycast's is ~10
        DwmSetWindowAttribute(w, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
        COLORREF border = kLine;
        s.drawBorder = FAILED(DwmSetWindowAttribute(w, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof border));
        DwmSetWindowAttribute(w, DWMWA_TRANSITIONS_FORCEDISABLED, &dark, sizeof dark);
        s.refilter(w);
        ShowWindow(w, SW_SHOWNOACTIVATE);
        HideCaret(nullptr);  // typing goes to the menu's field now, not the palette's
        MSG m{};
        BOOL got = TRUE;
        while (!s.done && IsWindowVisible(owner) && (got = GetMessageW(&m, nullptr, 0, 0)) > 0) {
            if (key(w, s, m)) continue;
            bool press = m.message == WM_LBUTTONDOWN || m.message == WM_RBUTTONDOWN || m.message == WM_MBUTTONDOWN ||
                         m.message == WM_NCLBUTTONDOWN || m.message == WM_NCRBUTTONDOWN;
            if (press && m.hwnd != w) break;  // a click elsewhere only closes the menu, as with a native one
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (got == 0) PostQuitMessage((int)m.wParam);
        ShowCaret(nullptr);
        DestroyWindow(w);
    }
    for (HFONT f : {s.header, s.row, s.key, s.icon, s.keyIcon}) DeleteObject(f);
    return s.chosen;
}

}  // namespace actionmenu
