// Shared dark palette, fonts and small drawing pieces (icon tiles, keycaps, popup menu items) for the
// palette and secondary windows. Drawing uses the stock DC brush and pen, so it creates no GDI objects.
#pragma once
#include <windows.h>
#include <cwctype>
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")

namespace theme {

inline constexpr COLORREF kBg = RGB(24, 24, 27), kSel = RGB(44, 44, 49), kText = RGB(240, 240, 243),
                          kSub = RGB(142, 142, 151), kDivider = RGB(42, 42, 46), kBorder = RGB(48, 48, 53),
                          kKeyBg = RGB(34, 34, 38), kKeyEdge = RGB(62, 62, 68), kFieldBg = RGB(34, 34, 38),
                          kHover = RGB(33, 33, 37), kFaint = RGB(104, 104, 112), kThumb = RGB(66, 66, 72);

// Palette acrylic: black tint opacity over the blurred desktop. GDI leaves every client pixel at alpha 0, so
// DWM adds the painted colours onto the tinted blur: fills stay lighter than the background, text keeps its edges.
inline constexpr BYTE kBlurTint = 0xE0;

// Icon tints: commands get a hue by area, content rows stay neutral.
inline constexpr COLORREF kBlue = RGB(92, 156, 255), kPurple = RGB(176, 128, 255), kOrange = RGB(255, 152, 72),
                          kGreen = RGB(72, 200, 128), kRed = RGB(255, 99, 99), kYellow = RGB(246, 196, 64),
                          kTeal = RGB(64, 196, 212), kPink = RGB(255, 112, 168), kGrey = RGB(150, 150, 160);

struct FaceQuery {
    const wchar_t* name;
    bool found;
};

inline BOOL CALLBACK findFace(const LOGFONTW* f, const TEXTMETRICW*, DWORD, LPARAM p) {
    auto* q = reinterpret_cast<FaceQuery*>(p);
    if (lstrcmpiW(f->lfFaceName, q->name) != 0) return TRUE;
    q->found = true;
    return FALSE;
}

inline bool installed(const wchar_t* face) {
    FaceQuery q{face, false};
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
    if (HDC dc = GetDC(nullptr)) {
        EnumFontFamiliesExW(dc, &lf, findFace, reinterpret_cast<LPARAM>(&q), 0);
        ReleaseDC(nullptr, dc);
    }
    return q.found;
}

// Prefers the Windows 11 variable family; once checked per process, no registry or file access.
inline const wchar_t* uiFace(bool display = false) {
    static const bool variable = installed(L"Segoe UI Variable Text");
    if (!variable) return L"Segoe UI";
    return display ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text";
}

// Windows 11's icon font, else Windows 10's; both use the same code points for the glyphs used here.
inline const wchar_t* iconFace() {
    static const bool fluent = installed(L"Segoe Fluent Icons");
    return fluent ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
}

inline HFONT font(int px, bool display = false, int weight = FW_NORMAL) {
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace(display));
}

inline HFONT iconFont(int px) {
    return CreateFontW(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, iconFace());
}

// `a` weighted by pct percent over `b`.
inline COLORREF mix(COLORREF a, COLORREF b, int pct) {
    auto c = [&](int x, int y) { return (x * pct + y * (100 - pct)) / 100; };
    return RGB(c(GetRValue(a), GetRValue(b)), c(GetGValue(a), GetGValue(b)), c(GetBValue(a), GetBValue(b)));
}

// shortcut: GDI RoundRect has no anti-aliasing, so corners step at small radii; move to Direct2D if they show.
inline void roundRect(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF edge) {
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH)), op = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, edge);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
}

// A rounded square tinted by `tint`, with the glyph from the icon font centred in it.
inline void tile(HDC dc, const RECT& r, wchar_t glyph, COLORREF tint, HFONT icons, int radius) {
    COLORREF fill = mix(tint, kBg, 22);
    roundRect(dc, r, radius, fill, fill);
    HGDIOBJ of = SelectObject(dc, icons);
    SetTextColor(dc, tint);
    RECT g = r;
    DrawTextW(dc, &glyph, 1, &g, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    SelectObject(dc, of);
}

inline void keycap(HDC dc, const RECT& r, const wchar_t* text, int radius) {
    roundRect(dc, r, radius, kKeyBg, kKeyEdge);
    SetTextColor(dc, kText);
    RECT t = r;
    DrawTextW(dc, text, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
}

// Popup menus in the palette's style: owner-drawn items whose item data is the label, '&' marking its key.
// The owner window forwards WM_MEASUREITEM, WM_DRAWITEM and WM_MENUCHAR to the three functions below.
inline void appendItem(HMENU menu, UINT_PTR id, const wchar_t* label) {
    AppendMenuW(menu, MF_OWNERDRAW, id, reinterpret_cast<const wchar_t*>(label));
}

inline void styleMenu(HMENU menu) {
    static const HBRUSH bg = CreateSolidBrush(kBg);  // one for the process; menus outlive any paint
    MENUINFO mi{sizeof mi};
    mi.fMask = MIM_BACKGROUND;
    mi.hbrBack = bg;
    SetMenuInfo(menu, &mi);
}

inline wchar_t mnemonic(const wchar_t* label) {
    for (const wchar_t* p = label; p && *p; ++p)
        if (*p == L'&') {
            if (p[1] != L'&') return (wchar_t)towupper(p[1]);
            ++p;
        }
    return 0;
}

inline int menuScale(int v, UINT dpi) { return MulDiv(v, (int)dpi, 96); }

inline void measureItem(MEASUREITEMSTRUCT* m, HFONT font, UINT dpi) {
    auto label = reinterpret_cast<const wchar_t*>(m->itemData);
    SIZE sz{};
    if (HDC dc = GetDC(nullptr)) {
        HGDIOBJ of = SelectObject(dc, font);
        RECT r{};
        DrawTextW(dc, label, -1, &r, DT_SINGLELINE | DT_CALCRECT | DT_HIDEPREFIX);
        sz.cx = r.right;
        SelectObject(dc, of);
        ReleaseDC(nullptr, dc);
    }
    int width = menuScale(12, dpi) + sz.cx + menuScale(32, dpi) + menuScale(20, dpi) + menuScale(8, dpi);
    m->itemWidth = (UINT)(width > menuScale(220, dpi) ? width : menuScale(220, dpi));
    m->itemHeight = (UINT)menuScale(32, dpi);
}

inline void drawItem(const DRAWITEMSTRUCT* d, HFONT font, HFONT keyFont, UINT dpi) {
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    SetDCBrushColor(dc, kBg);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    if (d->itemState & ODS_SELECTED)
        roundRect(dc, {r.left + menuScale(4, dpi), r.top, r.right - menuScale(4, dpi), r.bottom}, menuScale(8, dpi), kSel, kSel);
    SetBkMode(dc, TRANSPARENT);
    auto label = reinterpret_cast<const wchar_t*>(d->itemData);
    int keyW = menuScale(20, dpi), keyH = menuScale(20, dpi);
    RECT key{r.right - menuScale(12, dpi) - keyW, r.top + (r.bottom - r.top - keyH) / 2, 0, 0};
    key.right = key.left + keyW;
    key.bottom = key.top + keyH;
    if (wchar_t k = mnemonic(label)) {
        HGDIOBJ of = SelectObject(dc, keyFont);
        wchar_t text[2] = {k, 0};
        keycap(dc, key, text, menuScale(8, dpi));
        SelectObject(dc, of);
    }
    HGDIOBJ of = SelectObject(dc, font);
    SetTextColor(dc, (d->itemState & ODS_DISABLED) ? kSub : kText);
    RECT t{r.left + menuScale(16, dpi), r.top, key.left - menuScale(12, dpi), r.bottom};
    DrawTextW(dc, label, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_HIDEPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

// Owner-drawn items get no mnemonic handling from Windows: the '&' key runs its item, else a first letter selects.
inline LRESULT menuChar(HMENU menu, wchar_t ch) {
    ch = (wchar_t)towupper(ch);
    int count = GetMenuItemCount(menu), first = -1;
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW mi{sizeof mi};
        mi.fMask = MIIM_FTYPE | MIIM_DATA;
        if (!GetMenuItemInfoW(menu, (UINT)i, TRUE, &mi) || !(mi.fType & MFT_OWNERDRAW) || !mi.dwItemData) continue;
        auto label = reinterpret_cast<const wchar_t*>(mi.dwItemData);
        if (mnemonic(label) == ch) return MAKELRESULT(i, MNC_EXECUTE);
        if (first < 0 && towupper(label[0]) == ch) first = i;
    }
    return first >= 0 ? MAKELRESULT(first, MNC_SELECT) : MAKELRESULT(0, MNC_IGNORE);
}

}  // namespace theme
