// Onboarding window: a Slate dialog with three pages (welcome, import from Raycast, launcher shortcut).
// State lives in onboarding.h; this file owns the window, controls and the headless scene painter.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include "onboarding.h"
#include "settings.h"
#include "theme.h"
#include "ui.h"
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace onboardingui {

inline constexpr const wchar_t* kWindowClass = L"NanoCastOnboarding";
inline constexpr int kClientW = 660, kClientH = 460, kFooterH = 58;
inline constexpr UINT_PTR kCaptureSubclass = 0x746f;

enum : int { kImport = 201, kHotkey = 202, kTry = 203, kLogin = 204, kNotice = 205, kBack = 210, kSkip = 211 };

inline int P(int dip, UINT dpi) { return MulDiv(dip, static_cast<int>(dpi), 96); }

struct Hooks {
    std::function<std::wstring()> hotkey;                        // registered launcher hotkey, empty when none works
    std::function<std::wstring()> hotkeyNotice;                  // fallback warning shown under the keycaps
    std::function<std::wstring(const std::wstring&)> setHotkey;  // empty on success, else the inline error
    std::function<bool()> startsAtLogin;
    std::function<void(bool)> setStartAtLogin;
    std::function<void(HWND)> importRaycast;  // opens the existing Raycast import flow
    std::function<void()> tryHotkey;          // opens the palette so the shortcut can be checked
    std::function<void()> closed;             // user closed the wizard: mark onboarded and open the palette
};

struct Fonts {
    HFONT font = nullptr, smallFont = nullptr, title = nullptr, subtitle = nullptr, feature = nullptr, glyph = nullptr;
};

inline void freeFonts(Fonts& f) {
    for (HFONT* p : {&f.font, &f.smallFont, &f.title, &f.subtitle, &f.feature, &f.glyph}) {
        if (*p) DeleteObject(*p);
        *p = nullptr;
    }
}

inline Fonts makeFonts(UINT dpi) {
    Fonts f;
    f.font = theme::font(P(14, dpi));
    f.smallFont = theme::font(P(12, dpi));
    f.title = theme::font(P(26, dpi), true, FW_SEMIBOLD);
    f.subtitle = theme::font(P(14, dpi));
    f.feature = theme::font(P(13, dpi), false, FW_SEMIBOLD);
    f.glyph = theme::iconFont(P(18, dpi));
    return f;
}

struct View {
    onboarding::Step step = onboarding::Step::Welcome;
    std::wstring hotkey;
    std::wstring notice;
    bool noticeError = false;
    bool loginOn = false;
};

struct Feature {
    wchar_t glyph;
    COLORREF tint;
    const wchar_t* name;
    const wchar_t* desc;
};

inline constexpr Feature kFeatures[] = {
    {0xE8EF, theme::kOrange, L"Calculator", L"Math, units, dates, currency"},
    {0xE77F, theme::kOrange, L"Clipboard History", L"Search and paste your copies"},
    {0xE943, theme::kOrange, L"Snippets", L"Expand saved text anywhere"},
    {0xE70B, theme::kYellow, L"Notes", L"Markdown notes that float"},
    {0xEA86, theme::kBlue, L"Extensions", L"Run Raycast extensions"},
    {0xE7C4, theme::kGreen, L"Rooms", L"Save and restore windows"},
};
inline constexpr int kFeatureCount = static_cast<int>(sizeof kFeatures / sizeof kFeatures[0]);

struct Layout {
    RECT title{}, subtitle{};
    RECT cards[kFeatureCount]{}, tiles[kFeatureCount]{}, featureTitles[kFeatureCount]{},
        featureDescs[kFeatureCount]{};
    RECT importButton{}, importCaption{};
    RECT keycap{}, notice{}, tryButton{}, login{};
    RECT footerLine{}, back{}, skip{}, next{}, dots{};
};

inline Layout layoutFor(int width, int height, UINT dpi) {
    Layout l;
    auto dip = [dpi](int x, int y, int w, int h) -> RECT {
        return RECT{P(x, dpi), P(y, dpi), P(x + w, dpi), P(y + h, dpi)};
    };
    l.title = dip(30, 44, 600, 38);
    l.subtitle = dip(50, 88, 560, 42);
    const int cardW = 282, cardH = 58, gapX = 16, gapY = 10, startX = 40, startY = 154;
    for (int i = 0; i < kFeatureCount; ++i) {
        int col = i % 2, row = i / 2;
        int x = startX + col * (cardW + gapX), y = startY + row * (cardH + gapY);
        l.cards[i] = dip(x, y, cardW, cardH);
        l.tiles[i] = dip(x + 12, y + 13, 32, 32);
        l.featureTitles[i] = dip(x + 54, y + 8, cardW - 66, 20);
        l.featureDescs[i] = dip(x + 54, y + 29, cardW - 66, 18);
    }
    l.importButton = dip(225, 206, 210, 36);
    l.importCaption = dip(60, 258, 540, 44);
    l.keycap = dip(200, 132, 260, 36);
    l.notice = dip(50, 176, 560, 34);
    l.tryButton = dip(282, 220, 96, 32);
    l.login = dip(130, 272, 400, 42);

    int footerTop = height - P(kFooterH, dpi);
    int buttonH = P(30, dpi), buttonY = footerTop + (P(kFooterH, dpi) - buttonH) / 2;
    int right = width - P(24, dpi), nextW = P(104, dpi);
    l.next = {right - nextW, buttonY, right, buttonY + buttonH};
    l.skip = {l.next.left - P(8, dpi) - P(72, dpi), buttonY, l.next.left - P(8, dpi), buttonY + buttonH};
    l.back = {P(24, dpi), buttonY, P(24, dpi) + P(80, dpi), buttonY + buttonH};
    l.footerLine = {0, footerTop, width, footerTop + 1};
    l.dots = {0, footerTop, width, footerTop + P(kFooterH, dpi)};
    return l;
}

inline void drawButton(ui::Canvas& c, const RECT& r, const wchar_t* text, bool primary, HFONT font, UINT dpi) {
    COLORREF fill = primary ? ui::kAccent : ui::kField;
    COLORREF edge = primary ? fill : ui::kFieldEdge;
    c.shape(r, ui::scale(6, dpi), fill, edge, (std::max)(1, ui::scale(1, dpi)));
    c.text(text, -1, r, primary ? ui::kOnAccent : ui::kText, font,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

inline void drawKeycaps(ui::Canvas& c, const RECT& r, const std::wstring& text, HFONT font, UINT dpi) {
    ui::paintField(c, r, false, true, dpi);
    int pad = ui::scale(6, dpi);
    if (text.empty()) {
        RECT t{r.left + ui::scale(10, dpi), r.top, r.right - pad, r.bottom};
        c.text(L"Press a shortcut", -1, t, ui::kSub, font,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        return;
    }
    HFONT minor = ui::smallerFont(font, 0.9);
    HGDIOBJ old = SelectObject(c.dc, minor ? minor : font);
    int x = r.left + pad, capH = (r.bottom - r.top) - pad * 2 + ui::scale(2, dpi);
    int top = (r.top + r.bottom - capH) / 2;
    for (const std::wstring& key : ui::splitKeys(text)) {
        SIZE sz{};
        GetTextExtentPoint32W(c.dc, key.c_str(), static_cast<int>(key.size()), &sz);
        int capW = (std::max)(static_cast<int>(sz.cx) + ui::scale(14, dpi), capH);
        if (x + capW > r.right - pad) break;
        RECT cap{x, top, x + capW, top + capH};
        c.shape(cap, ui::scale(5, dpi), theme::kKeyBg, theme::kKeyEdge, (std::max)(1, ui::scale(1, dpi)));
        c.text(key.c_str(), static_cast<int>(key.size()), cap, ui::kText, minor ? minor : font,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        x += capW + ui::scale(4, dpi);
    }
    SelectObject(c.dc, old);
    if (minor) DeleteObject(minor);
}

inline void drawToggle(ui::Canvas& c, const RECT& r, bool on, HFONT font, UINT dpi) {
    int tw = ui::scale(36, dpi), th = ui::scale(20, dpi), ring = ui::scale(2, dpi);
    int cy = (r.top + r.bottom) / 2;
    RECT track{r.right - tw - ring - ui::scale(1, dpi), cy - th / 2, r.right - ring - ui::scale(1, dpi),
               cy - th / 2 + th};
    COLORREF trackFill = on ? ui::kAccent : ui::kField;
    c.shape(track, th / 2.0, trackFill, on ? trackFill : ui::kFieldEdge, on ? 0 : (std::max)(1, ui::scale(1, dpi)));
    int knob = th - ui::scale(6, dpi);
    int kx = on ? track.right - ui::scale(3, dpi) - knob : track.left + ui::scale(3, dpi);
    RECT k{kx, cy - knob / 2, kx + knob, cy - knob / 2 + knob};
    c.shape(k, knob / 2.0, on ? ui::kOnAccent : RGB(196, 196, 204), 0, 0);
    RECT textRect{r.left, r.top, track.left - ui::scale(16, dpi), r.bottom};
    HFONT minor = ui::smallerFont(font, 0.86);
    TEXTMETRICW tm{}, sm{};
    HGDIOBJ old = SelectObject(c.dc, font);
    GetTextMetricsW(c.dc, &tm);
    SelectObject(c.dc, minor ? minor : font);
    GetTextMetricsW(c.dc, &sm);
    SelectObject(c.dc, old);
    int gap = ui::scale(3, dpi), total = tm.tmHeight + gap + sm.tmHeight;
    RECT t = textRect;
    t.top = cy - total / 2;
    t.bottom = t.top + tm.tmHeight;
    c.text(L"Launch at login", -1, t, ui::kText, font, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RECT d = textRect;
    d.top = t.bottom + gap;
    d.bottom = d.top + sm.tmHeight;
    c.text(L"Open NanoCast in the background when you sign in.", -1, d, ui::kSub, minor ? minor : font,
           DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (minor) DeleteObject(minor);
}

inline const wchar_t* pageTitle(onboarding::Step step) {
    switch (step) {
    case onboarding::Step::Import: return L"Import from Raycast";
    case onboarding::Step::Shortcut: return L"Set Up Your Launcher";
    default: return L"Welcome to NanoCast";
    }
}

inline void paintPage(ui::Canvas& c, const View& v, const Layout& l, const Fonts& f, UINT dpi, bool scene) {
    c.fill(l.footerLine, theme::kDivider);
    c.text(pageTitle(v.step), -1, l.title, ui::kText, f.title,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    switch (v.step) {
    case onboarding::Step::Welcome: {
        c.text(L"Everything on your PC, one keystroke away.", -1, l.subtitle, ui::kSub, f.subtitle,
               DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        for (int i = 0; i < kFeatureCount; ++i) {
            c.shape(l.cards[(size_t)i], ui::scale(10, dpi), ui::kCard, ui::kCardEdge,
                    (std::max)(1, ui::scale(1, dpi)));
            theme::tile(c.dc, l.tiles[(size_t)i], kFeatures[i].glyph, kFeatures[i].tint, f.glyph,
                        ui::scale(8, dpi));
            c.text(kFeatures[i].name, -1, l.featureTitles[(size_t)i], ui::kText, f.feature,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            c.text(kFeatures[i].desc, -1, l.featureDescs[(size_t)i], ui::kSub, f.smallFont,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        break;
    }
    case onboarding::Step::Import: {
        c.text(L"Bring your shortcuts, favorites and clipboard history along.\nOptional \u2014 you can import later "
               L"from the launcher.",
               -1, l.subtitle, ui::kSub, f.subtitle, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        if (scene) {
            drawButton(c, l.importButton, L"Import from Raycast...", false, f.font, dpi);
            c.text(L"The import flow opens beside this window and brings quicklinks, snippets,\naliases, favorites, "
                   L"hotkeys and clipboard history.",
                   -1, l.importCaption, ui::kSub, f.smallFont, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        }
        break;
    }
    case onboarding::Step::Shortcut: {
        c.text(L"Choose the shortcut that opens NanoCast from anywhere.", -1, l.subtitle, ui::kSub, f.subtitle,
               DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        if (scene) {
            drawKeycaps(c, l.keycap, v.hotkey, f.font, dpi);
            if (!v.notice.empty())
                c.text(v.notice.c_str(), -1, l.notice, v.noticeError ? ui::kError : ui::kWarning, f.smallFont,
                       DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
            drawButton(c, l.tryButton, L"Try it", false, f.font, dpi);
            drawToggle(c, l.login, v.loginOn, f.font, dpi);
        }
        break;
    }
    }
    // Dots: one per page, the current one stretched and accented.
    int activeW = P(18, dpi), dotW = P(6, dpi), dotH = P(4, dpi), gap = P(6, dpi);
    int current = static_cast<int>(v.step), total = 0;
    for (int i = 0; i < onboarding::kStepCount; ++i) total += (i == current ? activeW : dotW) + (i ? gap : 0);
    int x = ((l.dots.left + l.dots.right) - total) / 2;
    int y = (l.dots.top + l.dots.bottom - dotH) / 2;
    for (int i = 0; i < onboarding::kStepCount; ++i) {
        int w = i == current ? activeW : dotW;
        RECT dot{x, y, x + w, y + dotH};
        c.shape(dot, dotH / 2.0, i == current ? ui::kAccent : RGB(78, 78, 86), 0, 0);
        x += w + gap;
    }
    if (!scene) return;
    if (v.step != onboarding::Step::Welcome) drawButton(c, l.back, L"Back", false, f.font, dpi);
    if (onboarding::showsSkip(v.step)) drawButton(c, l.skip, L"Skip", false, f.font, dpi);
    drawButton(c, l.next, onboarding::isLast(v.step) ? L"Get Started" : L"Next", true, f.font, dpi);
}

struct State {
    HWND hwnd = nullptr, importBtn = nullptr, hotkey = nullptr, tryBtn = nullptr, login = nullptr, notice = nullptr,
         back = nullptr, skip = nullptr, next = nullptr;
    Fonts fonts;
    UINT dpi = 96;
    View view;
    Layout layout;
    bool closing = false;
    std::vector<HWND> all;
};

inline State* g = nullptr;
inline bool g_classRegistered = false;
inline Hooks g_hooks;

inline void configure(Hooks hooks) { g_hooks = std::move(hooks); }

inline bool checked(HWND h) { return h && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
inline void setChecked(HWND h, bool on) {
    if (h) SendMessageW(h, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

inline void unregisterIfClosed() {
    if (!g && g_classRegistered) {
        if (UnregisterClassW(kWindowClass, GetModuleHandleW(nullptr))) g_classRegistered = false;
    }
}

inline void closeWizard(bool notify) {
    if (!g || !g->hwnd || g->closing) return;
    g->closing = true;
    HWND h = g->hwnd;
    DestroyWindow(h);
    unregisterIfClosed();
    if (notify && g_hooks.closed) g_hooks.closed();
}

inline void applyViewToControls() {
    if (!g) return;
    const View& v = g->view;
    auto show = [](HWND h, bool on) {
        if (h) ShowWindow(h, on ? SW_SHOW : SW_HIDE);
    };
    show(g->importBtn, v.step == onboarding::Step::Import);
    bool shortcut = v.step == onboarding::Step::Shortcut;
    show(g->hotkey, shortcut);
    show(g->tryBtn, shortcut);
    show(g->login, shortcut);
    show(g->notice, shortcut && !v.notice.empty());
    show(g->back, v.step != onboarding::Step::Welcome);
    show(g->skip, onboarding::showsSkip(v.step));
    if (g->next) SetWindowTextW(g->next, onboarding::isLast(v.step) ? L"Get Started" : L"Next");
    if (g->hotkey) SetWindowTextW(g->hotkey, v.hotkey.c_str());
    if (g->notice) {
        SetWindowTextW(g->notice, v.notice.c_str());
        ui::setTone(g->notice, v.noticeError ? ui::kToneError : ui::kToneWarning);
    }
    setChecked(g->login, v.loginOn);
}

inline void layout() {
    if (!g || !g->hwnd) return;
    RECT rc{};
    GetClientRect(g->hwnd, &rc);
    g->layout = layoutFor((int)rc.right, (int)rc.bottom, g->dpi);
    auto place = [](HWND h, const RECT& r) {
        if (h) MoveWindow(h, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
    };
    place(g->importBtn, g->layout.importButton);
    place(g->tryBtn, g->layout.tryButton);
    place(g->login, g->layout.login);
    place(g->notice, g->layout.notice);
    place(g->back, g->layout.back);
    place(g->skip, g->layout.skip);
    place(g->next, g->layout.next);
    if (g->hotkey) ui::placeKeycap(g->hotkey, g->layout.keycap, g->dpi);
    InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline void loadShortcutState() {
    if (!g) return;
    if (g_hooks.hotkey) g->view.hotkey = g_hooks.hotkey();
    if (g_hooks.hotkeyNotice) g->view.notice = g_hooks.hotkeyNotice();
    g->view.noticeError = false;
    if (g_hooks.startsAtLogin) g->view.loginOn = g_hooks.startsAtLogin();
}

inline void setStep(onboarding::Step step) {
    if (!g) return;
    if (step == onboarding::Step::Shortcut) loadShortcutState();
    g->view.step = step;
    applyViewToControls();
    layout();
    if (g->hotkey && step == onboarding::Step::Shortcut)
        SetFocus(g->hotkey);
    else if (g->next)
        SetFocus(g->next);
    InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline void primaryAction() {
    if (!g) return;
    if (onboarding::isLast(g->view.step))
        closeWizard(true);
    else
        setStep(onboarding::next(g->view.step));
}

inline void setNotice(const std::wstring& text, bool error) {
    if (!g) return;
    g->view.notice = text;
    g->view.noticeError = error;
    if (g->notice) {
        SetWindowTextW(g->notice, text.c_str());
        ui::setTone(g->notice, error ? ui::kToneError : ui::kToneWarning);
        ShowWindow(g->notice, g->view.step == onboarding::Step::Shortcut && !text.empty() ? SW_SHOW : SW_HIDE);
    }
    if (g->hwnd) InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline LRESULT CALLBACK captureProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        UINT vk = static_cast<UINT>(w);
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
        if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;
        if (vk == VK_ESCAPE && !mods) {
            PostMessageW(GetParent(h), WM_COMMAND, IDCANCEL, 0);
            return 0;
        }
        std::wstring text = settings::formatHotkey(mods, vk);
        if (text.empty()) return 0;  // a modifier by itself or a key that cannot be named
        const bool hasMod = (mods & (MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN)) != 0;
        const bool functionKey = vk >= VK_F1 && vk <= VK_F24;
        if (!hasMod && !functionKey) {
            setNotice(L"Include Ctrl, Alt, Shift or Win with the key.", true);
            return 0;
        }
        if (!g || !g_hooks.setHotkey) return 0;
        std::wstring error = g_hooks.setHotkey(text);
        if (!error.empty()) {
            setNotice(error, true);
            return 0;
        }
        g->view.hotkey = text;
        g->view.notice = g_hooks.hotkeyNotice ? g_hooks.hotkeyNotice() : std::wstring();
        g->view.noticeError = false;
        if (g->hotkey) SetWindowTextW(h, text.c_str());
        if (g->notice) {
            SetWindowTextW(g->notice, g->view.notice.c_str());
            ui::setTone(g->notice, ui::kToneWarning);
            ShowWindow(g->notice,
                       g->view.step == onboarding::Step::Shortcut && !g->view.notice.empty() ? SW_SHOW : SW_HIDE);
        }
        if (g->hwnd) InvalidateRect(g->hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_CHAR:
        return 0;
    case WM_PASTE:
    case WM_CUT:
    case WM_CLEAR:
        return 0;
    default:
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

inline HWND addControl(State* state, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
    HWND child = CreateWindowExW(0, cls, text, WS_CHILD | style, 0, 0, 10, 10, state->hwnd, (HMENU)(INT_PTR)id,
                                 GetModuleHandleW(nullptr), nullptr);
    if (child) {
        SendMessageW(child, WM_SETFONT, (WPARAM)state->fonts.font, FALSE);
        state->all.push_back(child);
    }
    return child;
}

inline void createControls(State* state) {
    const DWORD tab = WS_TABSTOP;
    state->importBtn = addControl(state, L"BUTTON", L"Import from Raycast...", tab | BS_PUSHBUTTON, kImport);
    state->hotkey = addControl(state, L"EDIT", L"", tab | ES_AUTOHSCROLL, kHotkey);
    if (state->hotkey) {
        SendMessageW(state->hotkey, EM_SETCUEBANNER, TRUE, (LPARAM)L"Press a shortcut");
        SetWindowSubclass(state->hotkey, captureProc, kCaptureSubclass, 0);
        ui::keycapField(state->hotkey, ui::kBg);
    }
    state->tryBtn = addControl(state, L"BUTTON", L"Try it", tab | BS_PUSHBUTTON, kTry);
    state->login = addControl(state, L"BUTTON", L"Launch at login", tab | BS_AUTOCHECKBOX, kLogin);
    ui::setDescription(state->login, L"Open NanoCast in the background when you sign in.");
    state->notice = addControl(state, L"STATIC", L"", SS_CENTER | SS_NOPREFIX, kNotice);
    if (state->notice) {
        SendMessageW(state->notice, WM_SETFONT, (WPARAM)state->fonts.smallFont, FALSE);
        ui::setTone(state->notice, ui::kToneWarning);
    }
    state->back = addControl(state, L"BUTTON", L"Back", tab | BS_PUSHBUTTON, kBack);
    state->skip = addControl(state, L"BUTTON", L"Skip", tab | BS_PUSHBUTTON, kSkip);
    state->next = addControl(state, L"BUTTON", L"Next", tab | BS_DEFPUSHBUTTON, IDOK);
}

inline LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        layout();
        return 0;
    case WM_DPICHANGED: {
        if (g) {
            g->dpi = HIWORD(w);
            Fonts old = g->fonts;
            g->fonts = makeFonts(g->dpi);
            freeFonts(old);
            for (HWND child : g->all)
                if (child)
                    SendMessageW(child, WM_SETFONT,
                                 (WPARAM)(child == g->notice ? g->fonts.smallFont : g->fonts.font), FALSE);
        }
        RECT* suggested = (RECT*)l;
        if (suggested)
            SetWindowPos(h, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        if (g) {
            ui::Canvas c(dc, ps.rcPaint, ui::kBg);
            paintPage(c, g->view, g->layout, g->fonts, g->dpi, false);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_COMMAND: {
        if (!g) return 0;
        int id = LOWORD(w);
        if (id == IDOK) {
            primaryAction();
            return 0;
        }
        if (id == IDCANCEL) {
            closeWizard(true);
            return 0;
        }
        if (HIWORD(w) == BN_CLICKED) {
            switch (id) {
            case kBack:
                setStep(onboarding::previous(g->view.step));
                return 0;
            case kSkip:
                setStep(onboarding::next(g->view.step));
                return 0;
            case kImport:
                if (g_hooks.importRaycast) g_hooks.importRaycast(h);
                return 0;
            case kTry:
                if (g_hooks.tryHotkey) g_hooks.tryHotkey();
                return 0;
            case kLogin: {
                bool on = checked(g->login);
                g->view.loginOn = on;
                if (g_hooks.setStartAtLogin) g_hooks.setStartAtLogin(on);
                return 0;
            }
            default:
                break;
            }
        }
        return 0;
    }
    case WM_CLOSE:
        closeWizard(true);
        return 0;
    case WM_DESTROY: {
        if (!g) return 0;
        State* state = g;
        g = nullptr;
        freeFonts(state->fonts);
        delete state;
        return 0;
    }
    default:
        break;
    }
    if (LRESULT out = 0; g && ui::handle(h, m, w, l, out, g->dpi, ui::kBg)) return out;
    return DefWindowProcW(h, m, w, l);
}

inline bool ensureWindow() {
    if (g) return true;
    auto* state = new State;
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
    state->dpi = dpiX;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!g_classRegistered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWindowClass;
        wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
        wc.hIconSm = wc.hIcon;
        if (!RegisterClassExW(&wc)) {
            delete state;
            return false;
        }
        g_classRegistered = true;
    }
    g = state;
    state->fonts = makeFonts(state->dpi);
    loadShortcutState();
    state->view.step = onboarding::Step::Welcome;
    state->view.noticeError = false;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    RECT size{0, 0, P(kClientW, state->dpi), P(kClientH, state->dpi)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, exStyle = WS_EX_APPWINDOW;
    AdjustWindowRectExForDpi(&size, style, FALSE, exStyle, state->dpi);
    int width = size.right - size.left, height = size.bottom - size.top;
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2;
    state->hwnd = CreateWindowExW(exStyle, kWindowClass, L"Welcome to NanoCast", style, x, y, width, height, nullptr,
                                  nullptr, inst, nullptr);
    if (!state->hwnd) {
        g = nullptr;
        if (g_classRegistered) {
            UnregisterClassW(kWindowClass, inst);
            g_classRegistered = false;
        }
        freeFonts(state->fonts);
        delete state;
        return false;
    }
    ui::frame(state->hwnd);
    createControls(state);
    if (!state->importBtn || !state->hotkey || !state->tryBtn || !state->login || !state->notice || !state->back ||
        !state->skip || !state->next) {
        DestroyWindow(state->hwnd);
        unregisterIfClosed();
        return false;
    }
    applyViewToControls();
    layout();
    return true;
}

inline void open() {
    if (g && g->hwnd) {
        if (IsIconic(g->hwnd)) ShowWindow(g->hwnd, SW_RESTORE);
        ShowWindow(g->hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(g->hwnd);
        return;
    }
    if (!ensureWindow()) return;
    ShowWindow(g->hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(g->hwnd);
    if (g->view.step == onboarding::Step::Shortcut)
        SetFocus(g->hotkey);
    else
        SetFocus(g->next);
}

inline bool handleMessage(MSG* msg) {
    if (!g || !g->hwnd || !msg) return false;
    HWND target = msg->hwnd;
    if (target != g->hwnd && !IsChild(g->hwnd, target)) return false;
    if ((msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN) && target == g->hotkey &&
        msg->wParam != VK_TAB && msg->wParam != VK_ESCAPE) {
        SendMessageW(target, msg->message, msg->wParam, msg->lParam);
        return true;
    }
    if (ui::enterPressesFocusedButton(msg)) return true;
    return IsDialogMessageW(g->hwnd, msg) != 0;
}

// ---- Headless scenes: --scene onboarding-welcome|onboarding-import|onboarding-shortcut|onboarding-shortcut-taken ----

inline bool isShotScene(const std::wstring& name) {
    return _wcsicmp(name.c_str(), L"onboarding-welcome") == 0 ||
           _wcsicmp(name.c_str(), L"onboarding-import") == 0 ||
           _wcsicmp(name.c_str(), L"onboarding-shortcut") == 0 ||
           _wcsicmp(name.c_str(), L"onboarding-shortcut-taken") == 0;
}

inline View sceneView(const std::wstring& name) {
    View v;
    if (_wcsicmp(name.c_str(), L"onboarding-import") == 0) {
        v.step = onboarding::Step::Import;
        v.hotkey = L"Alt+Space";
    } else if (_wcsicmp(name.c_str(), L"onboarding-shortcut") == 0) {
        v.step = onboarding::Step::Shortcut;
        v.hotkey = L"Alt+Space";
    } else if (_wcsicmp(name.c_str(), L"onboarding-shortcut-taken") == 0) {
        v.step = onboarding::Step::Shortcut;
        v.hotkey = L"Ctrl+Alt+Space";
        v.notice = L"Alt+Space is taken, so NanoCast is using Ctrl+Alt+Space.";
    } else {
        v.step = onboarding::Step::Welcome;
        v.hotkey = L"Alt+Space";
    }
    return v;
}

inline void sceneSize(UINT dpi, int& width, int& height) {
    width = P(kClientW, dpi);
    height = P(kClientH, dpi);
}

inline void paintScene(HDC dc, int width, int height, UINT dpi, const View& v) {
    Fonts fonts = makeFonts(dpi);
    Layout lay = layoutFor(width, height, dpi);
    {
        ui::Canvas c(dc, RECT{0, 0, width, height}, ui::kBg);
        paintPage(c, v, lay, fonts, dpi, true);
    }
    freeFonts(fonts);
}

inline std::string utf8Text(std::wstring_view text) {
    if (text.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out((size_t)needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), needed, nullptr, nullptr);
    return out;
}

inline std::string jsonString(std::wstring_view text) {
    std::string utf8 = utf8Text(text);
    static const char* const digits = "0123456789abcdef";
    std::string out = "\"";
    for (unsigned char ch : utf8) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch < 0x20) {
                out += "\\u00";
                out += digits[ch >> 4];
                out += digits[ch & 15];
            } else {
                out += (char)ch;
            }
        }
    }
    out += "\"";
    return out;
}

inline std::string rectString(const RECT& r) {
    return "[" + std::to_string(r.left) + "," + std::to_string(r.top) + "," + std::to_string(r.right) + "," +
           std::to_string(r.bottom) + "]";
}

inline bool rectInside(const RECT& inner, int width, int height) {
    return inner.left >= 0 && inner.top >= 0 && inner.right <= width && inner.bottom <= height;
}

inline std::string sceneTree(const std::wstring& scene, int width, int height, UINT dpi, const View& v) {
    Layout l = layoutFor(width, height, dpi);
    std::vector<std::string> elements;
    auto add = [&](const char* role, const char* key, const std::wstring& label, const std::wstring& text,
                   const RECT& rect, const std::string& extra = std::string()) {
        std::string e = "{\"role\":\"" + std::string(role) + "\",\"key\":\"" + std::string(key) + "\",\"label\":" +
                        jsonString(label) + ",\"text\":" + jsonString(text) + ",\"rect\":" + rectString(rect) +
                        ",\"clipped\":" + (rectInside(rect, width, height) ? "false" : "true");
        if (!extra.empty()) e += "," + extra;
        e += "}";
        elements.push_back(std::move(e));
    };
    add("heading", "onboarding.title", pageTitle(v.step), pageTitle(v.step), l.title);
    std::wstring subtitle;
    switch (v.step) {
    case onboarding::Step::Welcome: subtitle = L"Everything on your PC, one keystroke away."; break;
    case onboarding::Step::Import:
        subtitle = L"Bring your shortcuts, favorites and clipboard history along.\nOptional \u2014 you can import "
                   L"later from the launcher.";
        break;
    case onboarding::Step::Shortcut: subtitle = L"Choose the shortcut that opens NanoCast from anywhere."; break;
    }
    add("text", "onboarding.subtitle", subtitle, subtitle, l.subtitle);
    if (v.step == onboarding::Step::Welcome) {
        for (int i = 0; i < kFeatureCount; ++i) {
            std::string key = "feature." + std::to_string(i);
            add("onboarding-feature", key.c_str(), kFeatures[i].name, kFeatures[i].name, l.cards[(size_t)i],
                "\"subtitle\":" + jsonString(kFeatures[i].desc));
        }
    } else if (v.step == onboarding::Step::Import) {
        add("button", "onboarding.import", L"Import from Raycast...", L"Import from Raycast...", l.importButton);
        std::wstring caption = L"The import flow opens beside this window and brings quicklinks, snippets,\n"
                               L"aliases, favorites, hotkeys and clipboard history.";
        add("text", "onboarding.importCaption", caption, caption, l.importCaption);
    } else {
        add("keycap", "onboarding.keycap", L"Launcher shortcut", v.hotkey, l.keycap, "\"placeholder\":\"Press a shortcut\"");
        if (!v.notice.empty())
            add("notice", "onboarding.notice", v.notice, v.notice, l.notice,
                std::string("\"tone\":\"") + (v.noticeError ? "error" : "warning") + "\"");
        add("button", "onboarding.try", L"Try it", L"Try it", l.tryButton);
        add("toggle", "onboarding.login", L"Launch at login", L"Launch at login", l.login,
            "\"checked\":" + std::string(v.loginOn ? "true" : "false"));
    }
    if (v.step != onboarding::Step::Welcome) add("button", "onboarding.back", L"Back", L"Back", l.back);
    if (onboarding::showsSkip(v.step)) add("button", "onboarding.skip", L"Skip", L"Skip", l.skip);
    std::wstring next = onboarding::isLast(v.step) ? L"Get Started" : L"Next";
    add("button", "onboarding.next", next, next, l.next);
    add("progress", "onboarding.progress", L"", L"",
        l.dots, "\"step\":" + std::to_string((int)v.step) + ",\"steps\":" + std::to_string(onboarding::kStepCount));

    std::string out;
    out += "{\n  \"scene\": " + jsonString(scene);
    out += ",\n  \"query\": \"\"";
    out += ",\n  \"dpi\": " + std::to_string(dpi);
    out += ",\n  \"width\": " + std::to_string(width);
    out += ",\n  \"height\": " + std::to_string(height);
    out += ",\n  \"actionsOpen\": false";
    out += ",\n  \"window\": {\"role\":\"window\",\"key\":\"onboarding\",\"rect\":" + rectString(RECT{0, 0, width, height}) +
           "}";
    out += ",\n  \"elements\": [\n";
    for (size_t i = 0; i < elements.size(); ++i) {
        if (i) out += ",\n";
        out += "    " + elements[i];
    }
    out += "\n  ]\n}\n";
    return out;
}

}  // namespace onboardingui
