// Shared dark palette, fonts and small drawing pieces (icon tiles, keycaps) for the
// palette and secondary windows. Drawing uses the stock DC brush and pen, so it creates no GDI objects.
// Slate header: extracted from NanoCast for Windows, licensed under the GNU AGPL-3.0 (see LICENSE).
#pragma once
#include <windows.h>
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

}  // namespace theme
