// Shared dark palette and UI font choice for the palette and secondary windows.
#pragma once
#include <windows.h>

namespace theme {

inline constexpr COLORREF kBg = RGB(24, 24, 27), kSel = RGB(44, 44, 49), kText = RGB(240, 240, 243),
                          kSub = RGB(142, 142, 151), kDivider = RGB(42, 42, 46), kBorder = RGB(48, 48, 53),
                          kKeyBg = RGB(34, 34, 38), kKeyEdge = RGB(62, 62, 68), kFieldBg = RGB(34, 34, 38);

inline BOOL CALLBACK findVariable(const LOGFONTW* f, const TEXTMETRICW*, DWORD, LPARAM p) {
    if (lstrcmpiW(f->lfFaceName, L"Segoe UI Variable Text") == 0) {
        *reinterpret_cast<bool*>(p) = true;
        return FALSE;
    }
    return TRUE;
}

// Prefers the Windows 11 variable family; once checked per process, no registry or file access.
inline const wchar_t* uiFace(bool display = false) {
    static int installed = -1;
    if (installed < 0) {
        bool found = false;
        LOGFONTW lf{};
        lf.lfCharSet = DEFAULT_CHARSET;
        if (HDC dc = GetDC(nullptr)) {
            EnumFontFamiliesExW(dc, &lf, findVariable, reinterpret_cast<LPARAM>(&found), 0);
            ReleaseDC(nullptr, dc);
        }
        installed = found ? 1 : 0;
    }
    if (!installed) return L"Segoe UI";
    return display ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text";
}

inline HFONT font(int px, bool display = false, int weight = FW_NORMAL) {
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace(display));
}

}  // namespace theme
