// TinyGUI demo: a tiny dark Win32 app using only tinygui/ headers.
// AGPL-3.0, as Tinycast (see LICENSE).
//
// Normal launch opens a small window with owner-drawn controls and a tile grid.
// Headless (no window shown) flags, Rune-style:
//   --list-scenes            list scene names
//   --scene NAME             pick a scene (default: main)
//   --self-test              render offscreen and run pixel checks
//   --snap OUT.png|OUT.bmp   render offscreen, check pixels and save the image (alias: --render)
//   --tree OUT.json          write the element tree built from the same rects
//   --scale N                render at N times 96 dpi (1..4, default 1)
//   --settle                 run extra repaint passes before checking/capturing
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>
#include "theme.h"
#include "ui.h"
#include "gridtile.h"
#include "shot.h"
#include "elements.h"

#pragma comment(lib, "user32")
#pragma comment(lib, "shell32")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

constexpr wchar_t kClassName[] = L"TinyGuiDemoWindow";
constexpr int kClientW = 720, kClientH = 480;

enum : int { kIdEdit = 101, kIdKeycap, kIdCombo, kIdToggle, kIdSave, kIdCancel };

struct Scene {
    const wchar_t* name;
    int columns;
    bool subtitles;
    const wchar_t* status;
};

constexpr Scene kScenes[] = {
    {L"main", 4, true, L"Ready"},
    {L"compact", 5, false, L"Compact"},
};

struct TileDef {
    const wchar_t* title;
    const wchar_t* subtitle;
};

constexpr TileDef kTiles[4] = {
    {L"Calculator", L"Math and units"},
    {L"Notes", L"Markdown notes"},
    {L"Clipboard", L"Recent copies"},
    {L"Camera", L"Webcam preview"},
};

struct Demo {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    bool headless = false;
    HFONT titleFont = nullptr, bodyFont = nullptr, smallFont = nullptr, iconFont = nullptr, glyphFont = nullptr;
    HWND edit = nullptr, keycap = nullptr, combo = nullptr, toggle = nullptr, save = nullptr, cancel = nullptr;
    RECT iconRect{}, titleRect{}, subRect{}, statusRect{}, editRect{}, saveRect{}, cancelRect{}, toggleRect{},
         keycapFieldRect{}, comboFieldRect{}, colsLabelRect{}, sectionRect{};
    int columns = 4;
    bool subtitles = true;
    std::wstring statusText = L"Ready";
};

Demo* g_demo = nullptr;

inline int S(const Demo& d, int v) { return MulDiv(v, (int)d.dpi, 96); }

void writeNarrow(const std::string& text) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) out = GetStdHandle(STD_OUTPUT_HANDLE);
        if (!out || out == INVALID_HANDLE_VALUE) return;
    }
    DWORD written = 0;
    WriteFile(out, text.data(), (DWORD)text.size(), &written, nullptr);
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}

void writeLine(const std::wstring& text) { writeNarrow(narrow(text) + "\n"); }

void destroyFonts(Demo& d) {
    for (HFONT f : {d.titleFont, d.bodyFont, d.smallFont, d.iconFont, d.glyphFont})
        if (f) DeleteObject(f);
    d.titleFont = d.bodyFont = d.smallFont = d.iconFont = d.glyphFont = nullptr;
}

void createFonts(Demo& d) {
    destroyFonts(d);
    d.titleFont = theme::font(S(d, 22), true, FW_SEMIBOLD);
    d.bodyFont = theme::font(S(d, 14));
    d.smallFont = theme::font(S(d, 12));
    d.iconFont = theme::iconFont(S(d, 24));
    d.glyphFont = theme::iconFont(S(d, 28));
}

void setControlFonts(Demo& d) {
    for (HWND h : {d.edit, d.keycap, d.combo, d.toggle, d.save, d.cancel})
        if (h) SendMessageW(h, WM_SETFONT, (WPARAM)d.bodyFont, FALSE);
}

HWND addControl(const Demo& d, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
    HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, d.hwnd,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (h) SendMessageW(h, WM_SETFONT, (WPARAM)d.bodyFont, FALSE);
    return h;
}

bool createControls(Demo& d) {
    d.edit = addControl(d, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdEdit);
    if (!d.edit) return false;
    SendMessageW(d.edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search...");
    ui::field(d.edit);

    d.keycap = addControl(d, L"EDIT", L"Ctrl+Alt+Space", WS_TABSTOP | ES_AUTOHSCROLL, kIdKeycap);
    if (!d.keycap) return false;
    SendMessageW(d.keycap, EM_SETCUEBANNER, TRUE, (LPARAM)L"None");
    ui::keycapField(d.keycap, theme::kBg);

    d.combo = addControl(d, L"COMBOBOX", L"",
                         WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS, kIdCombo);
    if (!d.combo) return false;
    SendMessageW(d.combo, CB_ADDSTRING, 0, (LPARAM)L"4 columns");
    SendMessageW(d.combo, CB_ADDSTRING, 0, (LPARAM)L"5 columns");
    SendMessageW(d.combo, CB_SETCURSEL, (WPARAM)(d.columns == 5 ? 1 : 0), 0);
    ui::combo(d.combo, theme::kBg);

    d.toggle = addControl(d, L"BUTTON", L"Show &subtitles", WS_TABSTOP | BS_AUTOCHECKBOX, kIdToggle);
    if (!d.toggle) return false;
    ui::setDescription(d.toggle, L"Draw the second line under every tile.");
    SendMessageW(d.toggle, BM_SETCHECK, d.subtitles ? BST_CHECKED : BST_UNCHECKED, 0);

    d.save = addControl(d, L"BUTTON", L"Save", WS_TABSTOP | BS_DEFPUSHBUTTON, kIdSave);
    d.cancel = addControl(d, L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, kIdCancel);
    return d.save && d.cancel;
}

void layout(Demo& d) {
    d.iconRect = RECT{S(d, 16), S(d, 16), S(d, 56), S(d, 56)};
    d.titleRect = RECT{S(d, 68), S(d, 12), S(d, 480), S(d, 42)};
    d.subRect = RECT{S(d, 68), S(d, 42), S(d, 540), S(d, 64)};
    d.statusRect = RECT{S(d, 540), S(d, 22), S(d, 704), S(d, 46)};
    d.editRect = RECT{S(d, 16), S(d, 80), S(d, 300), S(d, 114)};
    d.saveRect = RECT{S(d, 312), S(d, 80), S(d, 396), S(d, 114)};
    d.cancelRect = RECT{S(d, 404), S(d, 80), S(d, 488), S(d, 114)};
    d.keycapFieldRect = RECT{S(d, 520), S(d, 80), S(d, 704), S(d, 114)};
    d.toggleRect = RECT{S(d, 16), S(d, 134), S(d, 330), S(d, 176)};
    d.colsLabelRect = RECT{S(d, 400), S(d, 138), S(d, 468), S(d, 172)};
    d.comboFieldRect = RECT{S(d, 476), S(d, 138), S(d, 660), S(d, 172)};
    d.sectionRect = RECT{S(d, 16), S(d, 196), S(d, 300), S(d, 216)};
    if (!d.hwnd) return;
    auto place = [&](HWND h, const RECT& r) {
        if (h) MoveWindow(h, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
    };
    if (d.edit) ui::placeField(d.edit, d.editRect, S(d, 10));
    place(d.save, d.saveRect);
    place(d.cancel, d.cancelRect);
    if (d.keycap) ui::placeKeycap(d.keycap, d.keycapFieldRect, d.dpi);
    place(d.toggle, d.toggleRect);
    if (d.combo) ui::placeCombo(d.combo, d.comboFieldRect, d.dpi, S(d, 96));
}

RECT tileRectAt(const Demo& d, const RECT& client, int index) {
    int columns = d.columns < 1 ? 1 : d.columns;
    SIZE tile = gridtile::tileSize(client.right, columns, (int)d.dpi, d.subtitles);
    int gap = S(d, gridtile::kGap);
    int total = columns * tile.cx + (columns - 1) * gap;
    int left = (client.right - total) / 2;
    int row = index / columns, col = index % columns;
    int top = S(d, 228) + row * (tile.cy + gap);
    int x = left + col * (tile.cx + gap);
    return RECT{x, top, x + tile.cx, top + tile.cy};
}

// Renders the keycap field or combo into a temporary bitmap so it can be captured without a visible window.
void paintSelfPainted(ui::Canvas& c, HWND ctl, UINT dpi, bool keycap) {
    RECT cr{};
    GetClientRect(ctl, &cr);
    int w = cr.right - cr.left, h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0) return;
    POINT org{0, 0};
    ClientToScreen(ctl, &org);
    ScreenToClient(GetParent(ctl), &org);
    HDC tmp = CreateCompatibleDC(c.dc);
    if (!tmp) return;
    HBITMAP bmp = CreateCompatibleBitmap(c.dc, w, h);
    if (!bmp) {
        DeleteDC(tmp);
        return;
    }
    HGDIOBJ old = SelectObject(tmp, bmp);
    if (keycap)
        ui::paintKeycaps(ctl, tmp, ui::packSurface(theme::kBg, dpi));
    else
        ui::paintCombo(ctl, tmp, ui::packSurface(theme::kBg, dpi));
    BitBlt(c.dc, org.x, org.y, w, h, tmp, 0, 0, SRCCOPY);
    SelectObject(tmp, old);
    DeleteObject(bmp);
    DeleteDC(tmp);
}

void paintScene(HDC target, const RECT& clip, const Demo& d, bool full) {
    RECT client{};
    GetClientRect(d.hwnd, &client);
    ui::Canvas c(target, clip, theme::kBg);
    theme::tile(c.dc, d.iconRect, 0xE8F2, theme::kBlue, d.iconFont, S(d, 10));
    c.text(L"TinyGUI demo", -1, d.titleRect, ui::kText, d.titleFont,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    c.text(L"Header-only Win32 + GDI controls and tiles", -1, d.subRect, ui::kSub, d.smallFont,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    c.text(d.statusText.c_str(), -1, d.statusRect, ui::kSub, d.smallFont,
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (full) {
        ui::paintField(c, d.editRect, false, true, d.dpi);
        std::wstring text = d.edit ? ui::windowText(d.edit) : std::wstring{};
        bool cue = text.empty();
        if (cue) text = L"Search...";
        RECT t{d.editRect.left + S(d, 10), d.editRect.top, d.editRect.right - S(d, 10), d.editRect.bottom};
        c.text(text.c_str(), (int)text.size(), t, cue ? ui::kSub : ui::kText, d.bodyFont,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        ui::paintButton(c.dc, d.saveRect, d.save, 0, theme::kBg, d.dpi);
        ui::paintButton(c.dc, d.cancelRect, d.cancel, 0, theme::kBg, d.dpi);
        ui::paintButton(c.dc, d.toggleRect, d.toggle, 0, theme::kBg, d.dpi);
        if (d.keycap) paintSelfPainted(c, d.keycap, d.dpi, true);
        if (d.combo) paintSelfPainted(c, d.combo, d.dpi, false);
    } else {
        ui::paintFields(c, d.hwnd, d.dpi);
    }
    c.text(L"Columns", -1, d.colsLabelRect, ui::kSub, d.smallFont,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    c.text(L"Tiles", -1, d.sectionRect, ui::kSub, d.smallFont,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    gridtile::Fonts fonts{d.bodyFont, d.smallFont, d.glyphFont, nullptr};
    for (int i = 0; i < 4; ++i) {
        RECT r = tileRectAt(d, client, i);
        gridtile::paintGridTile(c.dc, r, nullptr, kTiles[i].title, d.subtitles ? kTiles[i].subtitle : nullptr,
                                i == 1, false, (int)d.dpi, fonts);
    }
}

bool scanDifferent(const shot::Surface& img, const RECT& r, COLORREF color) {
    for (int y = r.top; y < r.bottom; ++y)
        for (int x = r.left; x < r.right; ++x)
            if (img.pixel(x, y) != color) return true;
    return false;
}

int countColor(const shot::Surface& img, const RECT& r, COLORREF color) {
    int n = 0;
    for (int y = r.top; y < r.bottom; ++y)
        for (int x = r.left; x < r.right; ++x)
            if (img.pixel(x, y) == color) ++n;
    return n;
}

bool verify(const Demo& d, const shot::Surface& img, int W, int H) {
    bool ok = true;
    auto expect = [&](bool condition, const wchar_t* what) {
        if (!condition) {
            ok = false;
            writeLine(std::wstring(L"check failed: ") + what);
        }
    };
    expect(img.pixel(S(d, 2), S(d, 2)) == theme::kBg, L"background");
    expect(img.pixel(d.iconRect.left + S(d, 3), (d.iconRect.top + d.iconRect.bottom) / 2) ==
               theme::mix(theme::kBlue, theme::kBg, 22),
           L"theme::tile fill");
    expect(scanDifferent(img, d.titleRect, theme::kBg), L"title text");
    expect(img.pixel(d.editRect.left + S(d, 4), (d.editRect.top + d.editRect.bottom) / 2) == ui::kField,
           L"field fill");
    expect(img.pixel(d.saveRect.left + S(d, 8), (d.saveRect.top + d.saveRect.bottom) / 2) == ui::kAccent,
           L"primary button fill");
    expect(countColor(img, d.cancelRect, ui::kField) > S(d, 30), L"secondary button fill");
    int accent = countColor(img, d.toggleRect, ui::kAccent);
    expect(d.subtitles ? accent > 0 : accent == 0, L"toggle state");
    expect(countColor(img, d.keycapFieldRect, theme::kKeyBg) > S(d, 15), L"keycap caps");
    expect(countColor(img, d.comboFieldRect, ui::kField) > S(d, 30), L"combo field");
    expect(scanDifferent(img, d.sectionRect, theme::kBg), L"section header");
    RECT client{0, 0, W, H};
    RECT idle = tileRectAt(d, client, 0);
    RECT sel = tileRectAt(d, client, 1);
    int idleMid = idle.top + gridtile::cellHeight(idle.right - idle.left, 1.0) / 2;
    int selMid = sel.top + gridtile::cellHeight(sel.right - sel.left, 1.0) / 2;
    expect(img.pixel(idle.left + S(d, 4), idleMid) == gridtile::kCellFill, L"idle tile fill");
    expect(img.pixel(sel.left, selMid) == gridtile::kRingColor, L"selected tile ring");
    expect(img.pixel(sel.left + S(d, 4), selMid) == theme::kSel, L"selected tile fill");
    int cell = idle.right - idle.left;
    RECT centre{idle.left + cell / 4, idle.top + cell / 4, idle.right - cell / 4, idle.top + 3 * cell / 4};
    expect(scanDifferent(img, centre, gridtile::kCellFill), L"tile placeholder glyph");
    RECT bounds{0, 0, 10, 10};
    expect(elements::contains(bounds, POINT{5, 5}) && !elements::contains(bounds, POINT{10, 5}),
           L"elements::contains");
    expect(elements::overlaps(bounds, RECT{5, 5, 15, 15}) && !elements::overlaps(bounds, RECT{10, 0, 20, 10}),
           L"elements::overlaps");
    expect(elements::clipped(RECT{-1, 0, 5, 5}, bounds) && !elements::clipped(RECT{0, 0, 10, 10}, bounds),
           L"elements::clipped");
    elements::Element probe;
    probe.key = L"a\"b";
    expect(elements::toJson({probe}).find("a\\\"b") != std::string::npos, L"elements::toJson escape");
    return ok;
}

std::vector<elements::Element> collectElements(const Demo& d) {
    RECT client{};
    GetClientRect(d.hwnd, &client);
    std::vector<elements::Element> out;
    auto add = [&](const wchar_t* key, const wchar_t* role, const wchar_t* label, const std::wstring& text,
                   const RECT& r, const wchar_t* state) {
        elements::Element e;
        e.key = key;
        e.role = role;
        e.label = label;
        e.text = text;
        e.rect = r;
        e.state = state;
        out.push_back(std::move(e));
    };
    add(L"title", L"label", L"TinyGUI demo", L"TinyGUI demo", d.titleRect, L"");
    add(L"icon", L"icon", L"TinyGUI", L"", d.iconRect, L"");
    std::wstring editText = d.edit ? ui::windowText(d.edit) : std::wstring{};
    add(L"search", L"textfield", L"Search", editText.empty() ? std::wstring(L"Search...") : editText, d.editRect,
        L"enabled");
    add(L"save", L"button", L"Save", L"Save", d.saveRect, L"enabled primary");
    add(L"cancel", L"button", L"Cancel", L"Cancel", d.cancelRect, L"enabled");
    add(L"show_subtitles", L"checkbox", L"Show subtitles", L"Show subtitles", d.toggleRect,
        d.subtitles ? L"checked enabled" : L"enabled");
    std::wstring keycapText = d.keycap ? ui::windowText(d.keycap) : std::wstring{};
    add(L"hotkey", L"keycap", L"Hotkey", keycapText, d.keycapFieldRect, L"enabled");
    add(L"columns_label", L"label", L"Columns", L"Columns", d.colsLabelRect, L"");
    add(L"columns", L"combobox", L"Columns", d.columns == 5 ? L"5 columns" : L"4 columns", d.comboFieldRect,
        L"enabled");
    add(L"section.tiles", L"header", L"Tiles", L"Tiles", d.sectionRect, L"");
    static const wchar_t* const keys[] = {L"tile.calculator", L"tile.notes", L"tile.clipboard", L"tile.camera"};
    for (int i = 0; i < 4; ++i) {
        RECT r = tileRectAt(d, client, i);
        std::wstring subtitle = d.subtitles ? kTiles[i].subtitle : L"";
        add(keys[i], L"tile", kTiles[i].title, subtitle, r, i == 1 ? L"selected" : L"");
    }
    return out;
}

LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Demo* d = g_demo;
    switch (m) {
    case WM_SIZE:
        if (d && d->hwnd == h) {
            layout(*d);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_DPICHANGED:
        if (d && d->hwnd == h) {
            d->dpi = HIWORD(w);
            createFonts(*d);
            setControlFonts(*d);
            const RECT* suggested = (const RECT*)l;
            if (suggested)
                SetWindowPos(h, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                             suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            layout(*d);
            InvalidateRect(h, nullptr, TRUE);
        }
        return 0;
    case WM_PAINT:
        if (!d || d->hwnd != h) break;
        {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(h, &ps);
            paintScene(dc, ps.rcPaint, *d, false);
            EndPaint(h, &ps);
        }
        return 0;
    case WM_COMMAND: {
        if (!d) return 0;
        int id = LOWORD(w), code = HIWORD(w);
        if (id == kIdCombo && code == CBN_SELCHANGE) {
            int sel = (int)SendMessageW(d->combo, CB_GETCURSEL, 0, 0);
            d->columns = sel == 1 ? 5 : 4;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (code == BN_CLICKED) {
            if (id == kIdToggle && d->toggle) {
                d->subtitles = SendMessageW(d->toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (id == kIdSave) {
                d->statusText = L"Saved.";
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (id == kIdCancel) {
                d->statusText = L"Ready";
                if (d->edit) SetWindowTextW(d->edit, L"");
                if (d->combo) SendMessageW(d->combo, CB_SETCURSEL, 0, 0);
                if (d->toggle) SendMessageW(d->toggle, BM_SETCHECK, BST_CHECKED, 0);
                d->columns = 4;
                d->subtitles = true;
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
        }
        return 0;
    }
    case WM_DESTROY:
        if (d && d->hwnd == h) {
            destroyFonts(*d);
            d->hwnd = nullptr;
        }
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    if (d) {
        if (LRESULT out = 0; ui::handle(h, m, w, l, out, d->dpi)) return out;
    }
    return DefWindowProcW(h, m, w, l);
}

bool createDemoWindow(Demo& d, bool headless) {
    d.headless = headless;
    createFonts(d);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        destroyFonts(d);
        return false;
    }
    int cw = S(d, kClientW), ch = S(d, kClientH);
    DWORD base = WS_CLIPCHILDREN;
    DWORD style = headless ? (WS_POPUP | base)
                           : ((WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX)) | base);
    int x = 0, y = 0, w = cw, h = ch;
    if (!headless) {
        RECT box{0, 0, cw, ch};
        AdjustWindowRectExForDpi(&box, style, FALSE, 0, d.dpi);
        w = box.right - box.left;
        h = box.bottom - box.top;
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        x = work.left + (work.right - work.left - w) / 2;
        y = work.top + (work.bottom - work.top - h) / 2;
    }
    g_demo = &d;
    d.hwnd = CreateWindowExW(0, kClassName, L"TinyGUI demo", style, x, y, w, h, nullptr, nullptr, inst, nullptr);
    if (!d.hwnd) {
        g_demo = nullptr;
        destroyFonts(d);
        return false;
    }
    if (!createControls(d)) {
        DestroyWindow(d.hwnd);
        g_demo = nullptr;
        return false;
    }
    layout(d);
    if (!headless) {
        ui::frame(d.hwnd);
        ShowWindow(d.hwnd, SW_SHOWNORMAL);
        UpdateWindow(d.hwnd);
        SetFocus(d.edit);
    }
    return true;
}

struct Options {
    bool headless = false, help = false, listScenes = false, selfTest = false, settle = false;
    std::wstring scene = L"main", snap, tree;
    int scale = 1;
};

void printUsage() {
    writeNarrow(
        "tinygui-demo: TinyGUI example app\n"
        "  (no arguments)            open the demo window\n"
        "  --self-test               headless offscreen render + pixel checks\n"
        "  --snap OUT.png|OUT.bmp    headless render, checks, save image (alias: --render)\n"
        "  --tree OUT.json           write the element tree from the same rects\n"
        "  --scene NAME              scene to render (see --list-scenes)\n"
        "  --list-scenes             list scene names\n"
        "  --scale N                 render at N x 96 dpi (1..4, default 1)\n"
        "  --settle                  run extra repaint passes before checking/capturing\n"
        "  --help                    show this help\n");
}

int runHeadless(const Options& opt) {
    if (opt.listScenes) {
        for (const Scene& s : kScenes) writeLine(s.name);
        return 0;
    }
    const Scene* scene = nullptr;
    for (const Scene& s : kScenes)
        if (opt.scene == s.name) scene = &s;
    if (!scene) {
        writeLine(L"tinygui-demo: unknown scene: " + opt.scene);
        return 2;
    }
    Demo d;
    d.headless = true;
    d.dpi = 96u * (UINT)opt.scale;
    d.columns = scene->columns;
    d.subtitles = scene->subtitles;
    d.statusText = scene->status;
    if (!createDemoWindow(d, true)) {
        writeLine(L"tinygui-demo: failed to create offscreen controls");
        return 1;
    }
    int W = S(d, kClientW), H = S(d, kClientH);
    shot::Surface surface;
    if (!surface.create(W, H, theme::kBg)) {
        writeLine(L"tinygui-demo: failed to create offscreen surface");
        DestroyWindow(d.hwnd);
        g_demo = nullptr;
        destroyFonts(d);
        return 1;
    }
    RECT full{0, 0, W, H};
    int passes = opt.settle ? 3 : 1;
    for (int pass = 0; pass < passes; ++pass) paintScene(surface.dc(), full, d, true);
    surface.flush();
    bool ok = verify(d, surface, W, H);
    if (!opt.snap.empty()) {
        if (!shot::save(surface, opt.snap.c_str())) {
            writeLine(L"tinygui-demo: failed to save " + opt.snap);
            ok = false;
        }
    }
    if (!opt.tree.empty()) {
        std::vector<elements::Element> els = collectElements(d);
        if (!elements::writeJson(opt.tree.c_str(), els)) {
            writeLine(L"tinygui-demo: failed to write " + opt.tree);
            ok = false;
        }
    }
    writeLine(L"tinygui-demo: scene " + opt.scene + L" " + std::to_wstring(W) + L"x" + std::to_wstring(H) +
              (ok ? L" checks passed" : L" checks FAILED"));
    if (!opt.snap.empty()) writeLine(L"tinygui-demo: saved " + opt.snap);
    if (!opt.tree.empty()) writeLine(L"tinygui-demo: wrote " + opt.tree);
    if (opt.selfTest) writeLine(ok ? L"tinygui-demo self-test: all passed" : L"tinygui-demo self-test: FAILED");
    DestroyWindow(d.hwnd);
    g_demo = nullptr;
    destroyFonts(d);
    return ok ? 0 : 1;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    Options opt;
    bool bad = false;
    if (argv) {
        for (int i = 1; i < argc && !bad; ++i) {
            std::wstring a = argv[i];
            if (a == L"--self-test") {
                opt.selfTest = true;
                opt.headless = true;
            } else if (a == L"--settle") {
                opt.settle = true;
                opt.headless = true;
            } else if (a == L"--list-scenes") {
                opt.listScenes = true;
                opt.headless = true;
            } else if (a == L"--help" || a == L"-h" || a == L"/?") {
                opt.help = true;
            } else if ((a == L"--scene" || a == L"--snap" || a == L"--render" || a == L"--tree" || a == L"--scale") &&
                       i + 1 < argc) {
                std::wstring value = argv[++i];
                opt.headless = true;
                if (a == L"--scene") {
                    opt.scene = value;
                } else if (a == L"--snap" || a == L"--render") {
                    opt.snap = value;
                } else if (a == L"--tree") {
                    opt.tree = value;
                } else {
                    wchar_t* end = nullptr;
                    long n = wcstol(value.c_str(), &end, 10);
                    if (!end || *end || n < 1 || n > 4)
                        bad = true;
                    else
                        opt.scale = (int)n;
                }
            } else {
                bad = true;
            }
        }
    }
    if (opt.help) {
        printUsage();
        if (argv) LocalFree(argv);
        return 0;
    }
    if (bad) {
        printUsage();
        if (argv) LocalFree(argv);
        return 2;
    }
    if (opt.headless) {
        int rc = runHeadless(opt);
        if (argv) LocalFree(argv);
        return rc;
    }
    if (argv) LocalFree(argv);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Demo d;
    UINT dpi = GetDpiForSystem();
    d.dpi = dpi ? dpi : 96;
    if (!createDemoWindow(d, false)) return 1;
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (ui::enterPressesFocusedButton(&msg) || IsDialogMessageW(d.hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    g_demo = nullptr;
    destroyFonts(d);
    return (int)msg.wParam;
}
