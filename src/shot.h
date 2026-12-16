// Headless screenshot mode helpers: CLI parsing, named scenes, PNG encoding through WIC and an offscreen
// painter for the Ctrl+K action popover. No visible window or runtime dependency. AGPL-3.0, as NanoCast.
#pragma once
#include <windows.h>
#include <objbase.h>
#include <ole2.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "actionmenu.h"
#include "theme.h"
#pragma comment(lib, "windowscodecs")
#pragma comment(lib, "ole32")
#pragma comment(lib, "uuid")

namespace shot {

struct Options {
    bool active = false;
    bool help = false;
    bool listScenes = false;
    bool settle = false;
    bool actions = false;
    bool hasQuery = false;
    bool hasSelect = false;
    bool hasDpi = false;
    bool hasScale = false;
    std::wstring outPath;
    std::wstring treePath;
    std::wstring sceneName;
    std::wstring query;
    std::wstring scriptPath;
    UINT dpi = 96;
    int select = 0;
    double scale = 1.0;
};

struct Scene {
    const wchar_t* name;
    const wchar_t* description;
    const wchar_t* query;
    bool actions;
};

inline constexpr Scene kScenes[] = {
    {L"home", L"Empty query: Favorites, Recent and Suggestions", L"", false},
    {L"apps", L"App and command results (query \"settings\")", L"settings", false},
    {L"calculator", L"Calculator answer card (query \"10 km to miles\")", L"10 km to miles", false},
    {L"fallback", L"Fallback-only query (query \"zzqxq\")", L"zzqxq", false},
    {L"actions", L"Ctrl+K action popover over \"settings\"", L"settings", true},
    {L"onboarding-welcome", L"Onboarding wizard: welcome page", L"", false},
    {L"onboarding-import", L"Onboarding wizard: import from Raycast page", L"", false},
    {L"onboarding-shortcut", L"Onboarding wizard: shortcut and launch at login page", L"", false},
    {L"onboarding-shortcut-taken", L"Onboarding wizard: shortcut conflict notice", L"", false},
};

inline bool isFlag(const std::wstring& arg) {
    static const wchar_t* const kFlags[] = {L"--shot", L"--snap", L"--query", L"--actions", L"--scene",
                                            L"--list-scenes", L"--tree", L"--settle", L"--dpi", L"--scale",
                                            L"--select", L"--script", L"--help", L"-h"};
    for (const wchar_t* flag : kFlags)
        if (arg == flag) return true;
    return false;
}

inline bool parseUInt(const std::wstring& text, unsigned long& out) {
    if (text.empty()) return false;
    wchar_t* end = nullptr;
    unsigned long value = wcstoul(text.c_str(), &end, 10);
    if (!end || *end != L'\0' || value > 100000ul) return false;
    out = value;
    return true;
}

inline bool parseArgs(int argc, wchar_t** argv, Options& out, std::wstring& error) {
    out = Options{};
    error.clear();
    if (!argv) return false;
    bool triggered = false;
    for (int i = 1; i < argc; ++i)
        if (argv[i] && isFlag(argv[i])) {
            triggered = true;
            break;
        }
    if (!triggered) return false;
    out.active = true;
    auto need = [&](int& i, const wchar_t* flag, std::wstring& value) {
        if (i + 1 >= argc) {
            error = std::wstring(L"missing value for ") + flag;
            return false;
        }
        value = argv[++i];
        return true;
    };
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i] ? argv[i] : L"";
        if (arg == L"--shot" || arg == L"--snap") {
            if (!need(i, arg.c_str(), out.outPath)) return true;
            if (out.outPath.empty()) {
                error = L"output path cannot be empty";
                return true;
            }
        } else if (arg == L"--query") {
            out.hasQuery = true;
            if (!need(i, L"--query", out.query)) return true;
        } else if (arg == L"--actions") {
            out.actions = true;
        } else if (arg == L"--scene") {
            if (!need(i, L"--scene", out.sceneName)) return true;
        } else if (arg == L"--list-scenes") {
            out.listScenes = true;
        } else if (arg == L"--tree") {
            if (!need(i, L"--tree", out.treePath)) return true;
            if (out.treePath.empty()) {
                error = L"tree path cannot be empty";
                return true;
            }
        } else if (arg == L"--settle") {
            out.settle = true;
        } else if (arg == L"--dpi") {
            std::wstring value;
            if (!need(i, L"--dpi", value)) return true;
            unsigned long n = 0;
            if (!parseUInt(value, n) || n < 48 || n > 384) {
                error = L"--dpi must be a whole number from 48 to 384 (such as 96, 120 or 144)";
                return true;
            }
            out.dpi = (UINT)n;
            out.hasDpi = true;
        } else if (arg == L"--scale") {
            std::wstring value;
            if (!need(i, L"--scale", value)) return true;
            wchar_t* end = nullptr;
            double scale = value.empty() ? 0.0 : wcstod(value.c_str(), &end);
            if (value.empty() || !end || *end != L'\0' || !std::isfinite(scale) || scale < 0.25 || scale > 4.0) {
                error = L"--scale must be a number from 0.25 to 4.0 (1.0 is 96 dpi)";
                return true;
            }
            out.scale = scale;
            out.dpi = (UINT)std::clamp((long)std::lround(96.0 * scale), 48L, 384L);
            out.hasScale = true;
        } else if (arg == L"--select") {
            std::wstring value;
            if (!need(i, L"--select", value)) return true;
            unsigned long n = 0;
            if (!parseUInt(value, n) || n > 10000ul) {
                error = L"--select must be a non-negative row index";
                return true;
            }
            out.select = (int)n;
            out.hasSelect = true;
        } else if (arg == L"--script") {
            if (!need(i, L"--script", out.scriptPath)) return true;
        } else if (arg == L"--help" || arg == L"-h") {
            out.help = true;
        } else {
            error = L"unknown option: " + arg;
            return true;
        }
    }
    if (out.help) return true;
    if (!out.sceneName.empty()) {
        const Scene* found = nullptr;
        for (const Scene& scene : kScenes)
            if (_wcsicmp(out.sceneName.c_str(), scene.name) == 0) {
                found = &scene;
                break;
            }
        if (!found) {
            error = L"unknown scene \"" + out.sceneName + L"\" (use --list-scenes)";
            return true;
        }
        out.sceneName = found->name;
        if (!out.hasQuery) out.query = found->query;
        if (found->actions) out.actions = true;
    }
    if (!out.listScenes && out.scriptPath.empty() && out.outPath.empty() && out.treePath.empty()) {
        error = L"no output requested: use --shot/--snap <out.png>, --tree <out.json>, or --list-scenes";
        return true;
    }
    return true;
}

inline std::wstring usage() {
    return L"NanoCast headless screenshots (no palette window, tray icon, or global hotkeys):\n"
           L"  nanocast.exe --shot <out.png> [options]\n"
           L"  nanocast.exe --snap <out.png> [options]     (alias of --shot)\n"
           L"  nanocast.exe --list-scenes\n"
           L"  nanocast.exe --tree <out.json> [--shot <out.png>] [options]\n"
           L"Options:\n"
           L"  --query <text>      Search text (overrides the scene's query)\n"
           L"  --actions           Show the Ctrl+K action popover over the selected row\n"
           L"  --scene <name>      Named scenario: home, apps, calculator, fallback, actions, onboarding-* (or custom with --query)\n"
           L"  --select <n>        Select row n (0-based) before capture/actions\n"
           L"  --dpi <n>           Render scale DPI, 48-384 (e.g. 96, 120, 144; default 96)\n"
           L"  --scale <n>         Render scale factor, 0.25-4.0 (1.5 = 144 dpi)\n"
           L"  --settle            Extra bounded wait until indexing, icon queue and helper are quiet\n"
           L"  --tree <out.json>   Write a JSON element/row tree with rects and state\n"
           L"  --script <file>     Reserved for scripted replay (not implemented in this build)\n"
           L"  --help              Show this help\n"
           L"Paths may be absolute or relative to the current directory. NanoCast uses %APPDATA% as-is;\n"
           L"point APPDATA at a sandbox folder to keep snapshots away from real user data.\n";
}

inline std::wstring scenesText() {
    std::wstring out = L"Scenes (use with --scene <name>):\n";
    for (const Scene& scene : kScenes) {
        out += L"  ";
        out += scene.name;
        out += L"\t";
        out += scene.description;
        out += L"\n";
    }
    return out;
}

inline std::string escapeJson(std::wstring_view text) {
    if (text.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string utf8((size_t)needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), utf8.data(), needed, nullptr, nullptr);
    static const char* const kHex = "0123456789abcdef";
    std::string out;
    out.reserve(utf8.size() + 8);
    for (unsigned char c : utf8) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                out += "\\u00";
                out += kHex[c >> 4];
                out += kHex[c & 15];
            } else {
                out += (char)c;
            }
        }
    }
    return out;
}

inline bool rectInside(const RECT& inner, const RECT& outer) {
    return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right && inner.bottom <= outer.bottom;
}

inline bool writeBytes(const std::wstring& path, const void* data, size_t size, std::wstring& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"could not open \"" + path + L"\" for writing (error " + std::to_wstring(GetLastError()) + L")";
        return false;
    }
    const BYTE* p = static_cast<const BYTE*>(data);
    size_t left = size;
    while (left) {
        DWORD chunk = (DWORD)(std::min)(left, (size_t)1u << 30);
        DWORD written = 0;
        if (!WriteFile(file, p, chunk, &written, nullptr) || written != chunk) {
            DWORD code = GetLastError();
            CloseHandle(file);
            error = L"could not write \"" + path + L"\" (error " + std::to_wstring(code) + L")";
            return false;
        }
        p += chunk;
        left -= chunk;
    }
    if (!CloseHandle(file)) {
        error = L"could not finish writing \"" + path + L"\" (error " + std::to_wstring(GetLastError()) + L")";
        return false;
    }
    return true;
}

template <class T>
inline void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

// Encodes a top-down 32bpp BGRA DIB (alpha is ignored and written opaque) as PNG through WIC.
inline bool savePng(const std::wstring& path, UINT width, UINT height, const void* pixels, std::wstring& error) {
    error.clear();
    if (!pixels || width == 0 || height == 0 || width > 16384 || height > 16384) {
        error = L"invalid image dimensions";
        return false;
    }
    if ((size_t)width * height > ((size_t)1 << 28) / 4) {
        error = L"image too large";
        return false;
    }
    std::vector<BYTE> pixelsCopy((size_t)width * height * 4);
    memcpy(pixelsCopy.data(), pixels, pixelsCopy.size());
    for (size_t i = 3; i < pixelsCopy.size(); i += 4) pixelsCopy[i] = 255;  // GDI leaves DIB alpha at zero

    IWICImagingFactory* factory = nullptr;
    IWICBitmap* bitmap = nullptr;
    IStream* memStream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool ok = false;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
        error = L"could not create the WIC imaging factory";
    } else if (FAILED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGRA, width * 4,
                                                       (UINT)pixelsCopy.size(), pixelsCopy.data(), &bitmap))) {
        error = L"could not wrap the screenshot pixels";
    } else if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memStream))) {
        error = L"could not create the PNG output stream";
    } else if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
               FAILED(encoder->Initialize(memStream, WICBitmapEncoderNoCache)) ||
               FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr))) {
        error = L"could not initialize the PNG encoder";
    } else {
        frame->SetSize(width, height);
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        frame->SetPixelFormat(&format);
        if (FAILED(frame->WriteSource(bitmap, nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
            error = L"could not encode the PNG";
        } else {
            STATSTG stat{};
            HGLOBAL mem = nullptr;
            if (FAILED(memStream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart <= 0) {
                error = L"the encoded PNG is empty";
            } else if (FAILED(GetHGlobalFromStream(memStream, &mem)) || !mem) {
                error = L"could not read the encoded PNG memory";
            } else if (auto* raw = GlobalLock(mem)) {
                ok = writeBytes(path, raw, (size_t)stat.cbSize.QuadPart, error);
                GlobalUnlock(mem);
            } else {
                error = L"could not lock the encoded PNG memory";
            }
        }
    }
    release(frame);
    release(encoder);
    release(memStream);
    release(bitmap);
    release(factory);
    return ok;
}

struct PopoverGeometry {
    RECT rect{};
    std::vector<int> shown;
    actionmenu::Layout layout;
    int width = 0;
    int height = 0;
    int maxHeight = 0;
};

// anchored at its bottom-right corner, in the same client coordinates as the palette.
inline bool layoutActionPopover(POINT anchor, UINT dpi, const std::vector<actionmenu::Entry>& entries,
                                PopoverGeometry& out) {
    if (entries.empty()) return false;
    out = PopoverGeometry{};
    out.shown = actionmenu::filter(entries, L"");
    out.layout = actionmenu::layout(entries, out.shown, dpi);
    out.width = actionmenu::S(actionmenu::kWidth, dpi);
    out.maxHeight = actionmenu::S(actionmenu::kMaxHeight, dpi);
    out.height = actionmenu::height(out.layout.content, out.maxHeight, dpi);
    out.rect = {anchor.x - out.width, anchor.y - out.height, anchor.x, anchor.y};
    return true;
}

// Mirrors actionmenu::paint into an offscreen DC, clipped to `bounds`, without creating a window.
inline void drawActionPopover(HDC dc, const RECT& bounds, const PopoverGeometry& geo, const std::wstring& title,
                              const std::vector<actionmenu::Entry>& entries, UINT dpi) {
    using namespace actionmenu;
    HFONT headerFont = theme::font(S(12, dpi));
    HFONT rowFont = theme::font(S(14, dpi));
    HFONT keyFont = theme::font(S(12, dpi));
    HFONT iconFont = theme::iconFont(S(16, dpi));
    HFONT keyIconFont = theme::iconFont(S(12, dpi));
    State state{&entries, title.c_str(), dpi, {geo.rect.right, geo.rect.bottom}, geo.maxHeight,
                true, headerFont, rowFont, keyFont, iconFont, keyIconFont};
    state.query.clear();
    state.shown = geo.shown;
    state.lay = geo.layout;
    state.sel = state.shown.empty() ? -1 : 0;
    state.scroll = 0;

    int savedOuter = SaveDC(dc);
    IntersectClipRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom);
    SetViewportOrgEx(dc, geo.rect.left, geo.rect.top, nullptr);
    RECT rc{0, 0, geo.width, geo.height};
    auto fillRect = [&](const RECT& r, COLORREF color) {
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    };
    fillRect(rc, kBg);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, state.header);

    SetTextColor(dc, theme::kSub);
    RECT head{S(kInset, dpi), 0, rc.right - S(kInset, dpi), S(kHeader, dpi)};
    DrawTextW(dc, state.title ? state.title : L"Actions", -1, &head,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);

    int listTop = S(kHeader, dpi);
    int listHeight = rc.bottom - chrome(dpi);
    int listBottom = listTop + listHeight;
    int rowH = S(kRow, dpi);
    int savedList = SaveDC(dc);
    IntersectClipRect(dc, 0, listTop, rc.right, listBottom);
    for (size_t i = 0; i < state.shown.size(); ++i) {
        const Entry& entry = entries[(size_t)state.shown[i]];
        int y = listTop + state.lay.tops[i] - state.scroll;
        if (y >= listBottom || y + rowH <= listTop) continue;
        if (i && entry.group != entries[(size_t)state.shown[i - 1]].group) {
            int line = y - (S(kDivider, dpi) + 1) / 2;
            fillRect(RECT{0, line, rc.right, line + 1}, kLine);
        }
        bool selected = (int)i == state.sel;
        if (selected)
            theme::roundRect(dc, {S(6, dpi), y, rc.right - S(6, dpi), y + rowH}, S(12, dpi), kSel, kSel);
        SelectObject(dc, state.icon);
        SetTextColor(dc, theme::kText);
        RECT iconRect{S(kInset, dpi), y, S(kInset + 16, dpi), y + rowH};
        DrawTextW(dc, &entry.glyph, 1, &iconRect, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        int capsLeft = keycaps(dc, state, entry.keys, rc.right - S(14, dpi), y + rowH / 2, selected ? kSel : kBg);
        SelectObject(dc, state.row);
        SetTextColor(dc, theme::kText);
        RECT textRect{S(kLabel, dpi), y, capsLeft - S(kGap, dpi), y + rowH};
        DrawTextW(dc, entry.label, -1, &textRect, DT_SINGLELINE | DT_VCENTER | DT_HIDEPREFIX | DT_END_ELLIPSIS);
    }
    if (state.shown.empty()) {
        SelectObject(dc, state.row);
        SetTextColor(dc, theme::kSub);
        RECT none{S(kInset, dpi), listTop, rc.right - S(kInset, dpi), listTop + rowH};
        DrawTextW(dc, L"No actions", -1, &none, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    }
    RestoreDC(dc, savedList);

    int searchTop = rc.bottom - S(kSearch, dpi);
    fillRect(RECT{0, searchTop - 1, rc.right, searchTop}, kLine);
    SelectObject(dc, state.row);
    RECT field{S(kInset, dpi), searchTop, rc.right - S(kInset, dpi), rc.bottom};
    SIZE typed{};
    if (state.query.empty()) {
        SetTextColor(dc, theme::kFaint);
        DrawTextW(dc, L"Search for actions...", -1, &field, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    } else {
        SetTextColor(dc, theme::kText);
        DrawTextW(dc, state.query.c_str(), (int)state.query.size(), &field,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        GetTextExtentPoint32W(dc, state.query.c_str(), (int)state.query.size(), &typed);
    }
    int caretX = field.left + (typed.cx < field.right - field.left ? typed.cx : field.right - field.left);
    int mid = searchTop + S(kSearch, dpi) / 2;
    fillRect(RECT{caretX, mid - S(8, dpi), caretX + 1, mid + S(8, dpi)}, theme::kText);
    if (state.drawBorder) {
        SetDCBrushColor(dc, kLine);
        FrameRect(dc, &rc, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    RestoreDC(dc, savedOuter);
    for (HFONT f : {headerFont, rowFont, keyFont, iconFont, keyIconFont}) DeleteObject(f);
}

}  // namespace shot
