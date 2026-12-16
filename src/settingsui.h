// Settings window: sidebar pages of grouped rows (label and description left, control right) that edit
// settings.ini in place through settings.h. Created on first use and destroyed on close, like Notes and
// AI Chat. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "dictationlanguages.h"
#include "idletrim.h"
#include "settings.h"
#include "speechpacks.h"
#include "theme.h"
#include "ui.h"
#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")
#pragma comment(lib, "uuid")
#pragma comment(lib, "uxtheme")

namespace settingsui {

inline constexpr const wchar_t* kWindowClass = L"NanoCastSettings";

enum : int {
    kSidebarId = 100,
    kStartLogin = 101,
    kHotkeyLabel = 102,
    kHotkeyEdit = 103,
    kHotkeyClear = 104,
    kClipHotkeyLabel = 105,
    kClipHotkeyEdit = 106,
    kClipHotkeyClear = 107,
    kUninstallLabel = 108,
    kUninstallEdit = 109,
    kUninstallClear = 110,
    kCheckUpdates = 111,
    kConfirmSystem = 112,
    kSnippetKeywords = 113,
    kClipboardHistory = 114,
    kErrHotkey = 115,
    kErrClipHotkey = 116,
    kErrUninstall = 117,
    kExtensions = 120,
    kQuickActions = 121,
    kAiEnabled = 122,
    kAiProviderLabel = 123,
    kAiProvider = 124,
    kAiModelLabel = 125,
    kAiModel = 126,
    kAiBaseUrlLabel = 127,
    kAiBaseUrl = 128,
    kSetApiKey = 129,
    kMcpEnabled = 131,
    kOpenMcp = 132,
    kDictation = 133,
    kDictationLanguageLabel = 134,
    kDictationLanguage = 135,
    kCamera = 136,
    kSyncEnabled = 137,
    kSyncBrowse = 138,
    kSyncFolder = 139,
    kOpenIni = 140,
    kOpenData = 141,
    kAdvancedNote = 142,
    kErrAiBaseUrl = 143,
    kEditAliases = 144,
    kEditQuicklinks = 145,
    kSyncFolderLabel = 146,
    kShowWelcome = 147,
    kSpeechPack = 148,
};

enum Page : int { kPageGeneral, kPageHotkeys, kPageFeatures, kPageAi, kPageAdvanced, kPageCount };

struct Hooks {
    std::function<bool()> startsAtLogin;
    std::function<void(bool)> setStartAtLogin;
    std::function<void()> applySettings;
    std::function<void()> promptApiKey;
    std::function<bool(const std::wstring&)> hotkeyFree;
    std::function<void()> showWelcome;
    std::function<void(HWND)> captureWin;
};

// One line of a card. A toggle fills its row and draws its own title and description; the other kinds
// put a title (label static, or painted text for a button row) and a description left, the control right.
enum class Kind { Toggle, Field, Keycap, Combo, Button };
struct Row {
    Kind kind = Kind::Toggle;
    HWND ctl = nullptr, label = nullptr, extra = nullptr, err = nullptr;
    const wchar_t* title = nullptr;
    const wchar_t* desc = nullptr;
    int ctlW = 0, extraW = 0;  // DIPs
    RECT rc{}, titleRc{}, descRc{};
};
struct Section {
    const wchar_t* title = nullptr;
    std::vector<Row> rows;
    RECT card{}, header{};
};
struct PageView {
    const wchar_t* name = nullptr;
    const wchar_t* icon = nullptr;  // Segoe MDL2 Assets glyph
    std::vector<Section> sections;
    HWND note = nullptr;
};

struct State {
    HWND hwnd = nullptr, sidebar = nullptr;
    HWND startLogin = nullptr, hotkeyLabel = nullptr, hotkey = nullptr, hotkeyClear = nullptr;
    HWND clipHotkeyLabel = nullptr, clipHotkey = nullptr, clipHotkeyClear = nullptr;
    HWND uninstallLabel = nullptr, uninstallKey = nullptr, uninstallClear = nullptr;
    HWND checkUpdates = nullptr, confirmSystem = nullptr, snippetKeywords = nullptr, clipboardHistory = nullptr;
    HWND errHotkey = nullptr, errClipHotkey = nullptr, errUninstall = nullptr;
    HWND extensions = nullptr, quickActions = nullptr, aiEnabled = nullptr, providerLabel = nullptr;
    HWND aiProvider = nullptr, modelLabel = nullptr, aiModel = nullptr, baseUrlLabel = nullptr, aiBaseUrl = nullptr,
         setApiKey = nullptr, errAiBaseUrl = nullptr, mcpEnabled = nullptr, openMcp = nullptr, dictation = nullptr,
         languageLabel = nullptr, dictationLanguage = nullptr, camera = nullptr, syncEnabled = nullptr,
         syncFolderLabel = nullptr, syncFolder = nullptr, syncBrowse = nullptr;
    HWND openIni = nullptr, openData = nullptr, editAliases = nullptr, editQuicklinks = nullptr, showWelcome = nullptr,
         note = nullptr, ok = nullptr, cancel = nullptr;
    HFONT font = nullptr, smallFont = nullptr, titleFont = nullptr, headerFont = nullptr, iconFont = nullptr;
    UINT dpi = 96;
    int tabIndex = 0;
    bool startAtLogin = false;
    std::vector<dictationlanguages::Language> languages;
    bool updatingLanguages = false;
    HWND speechPack = nullptr;
    std::optional<std::vector<std::wstring>> availableSpeech;
    std::wstring packDescription;
    settings::Values loaded;
    std::vector<PageView> pages;
    std::vector<HWND> all;
};

inline State* g = nullptr;
inline bool g_classRegistered = false;
inline std::wstring g_settingsPath, g_dataDir;
inline Hooks g_hooks;
inline speechpacks::Installation g_install;
inline UINT_PTR g_packTimer = 0;
inline constexpr UINT kLanguageChanged = WM_APP + 1;

inline void configure(const std::wstring& settingsPath, const std::wstring& dataDir, Hooks hooks) {
    g_settingsPath = settingsPath;
    g_dataDir = dataDir;
    g_hooks = std::move(hooks);
}

inline int S(int v) { return MulDiv(v, (int)(g ? g->dpi : 96), 96); }

// Window size in DIPs: the tallest page (AI) fits without scrolling.
// shortcut: pages do not scroll; add scrolling if a page outgrows kClientH.
inline constexpr int kClientW = 820, kClientH = 668, kSidebarW = 212, kRowH = 60, kFooterH = 64;

inline std::wstring windowText(HWND h) {
    if (!h) return L"";
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return L"";
    std::wstring out((size_t)len + 1, L'\0');
    int got = GetWindowTextW(h, out.data(), len + 1);
    out.resize(got > 0 ? (size_t)got : 0);
    return out;
}

inline bool checked(HWND h) { return h && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
inline void setChecked(HWND h, bool on) {
    if (h) SendMessageW(h, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

inline bool isCaptureEdit(HWND h) {
    return g && (h == g->hotkey || h == g->clipHotkey || h == g->uninstallKey);
}

inline void unregisterIfClosed() {
    if (!g && g_classRegistered) {
        if (UnregisterClassW(kWindowClass, GetModuleHandleW(nullptr))) g_classRegistered = false;
    }
}

inline void closeRequested() {
    if (!g || !g->hwnd) return;
    DestroyWindow(g->hwnd);
    unregisterIfClosed();
    idletrim::release();
}

inline void updateBaseUrlCue() {
    if (!g || !g->aiBaseUrl || !g->aiProvider) return;
    int sel = (int)SendMessageW(g->aiProvider, CB_GETCURSEL, 0, 0);
    ai::Provider provider = sel == 1 ? ai::Provider::Anthropic : ai::Provider::OpenAICompatible;
    std::wstring cue = ai::defaultBaseUrl(provider);
    SendMessageW(g->aiBaseUrl, EM_SETCUEBANNER, TRUE, (LPARAM)cue.c_str());
}

inline void showLanguages(bool filtering) {
    HWND combo = g->dictationLanguage;
    if (!filtering && SendMessageW(combo, CB_GETCOUNT, 0, 0) == (LRESULT)g->languages.size()) return;
    auto text = windowText(combo);
    auto caret = SendMessageW(combo, CB_GETEDITSEL, 0, 0);
    g->updatingLanguages = true;
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const auto& language : g->languages) {
        if (!filtering || language.matches(text))
            SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)language.label.c_str());
    }
    if (filtering) SendMessageW(combo, CB_SHOWDROPDOWN, SendMessageW(combo, CB_GETCOUNT, 0, 0) > 0, 0);
    // Resetting and opening a native combo can replace the edit text and selection.
    auto selected = filtering ? CB_ERR : SendMessageW(combo, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)text.c_str());
    if (selected == CB_ERR)
        SetWindowTextW(combo, text.c_str());
    else
        SendMessageW(combo, CB_SETCURSEL, selected, 0);
    SendMessageW(combo, CB_SETEDITSEL, 0, caret);
    g->updatingLanguages = false;
}

inline void fillControls(const settings::Values& v) {
    setChecked(g->startLogin, g->startAtLogin);
    SetWindowTextW(g->hotkey, v.hotkey.c_str());
    SetWindowTextW(g->clipHotkey, v.clipboardHotkey.c_str());
    SetWindowTextW(g->uninstallKey, v.uninstallKey.c_str());
    setChecked(g->checkUpdates, v.checkUpdates);
    setChecked(g->confirmSystem, v.confirmSystemCommands);
    setChecked(g->snippetKeywords, v.snippetKeywords);
    setChecked(g->clipboardHistory, v.clipboardHistory);
    setChecked(g->extensions, v.extensionsEnabled);
    setChecked(g->quickActions, v.quickActionsEnabled);
    setChecked(g->aiEnabled, v.aiEnabled);
    SendMessageW(g->aiProvider, CB_SETCURSEL, v.aiProvider == ai::Provider::Anthropic ? 1 : 0, 0);
    SetWindowTextW(g->aiModel, v.aiModel.c_str());
    SetWindowTextW(g->aiBaseUrl, v.aiBaseUrl.c_str());
    setChecked(g->mcpEnabled, v.mcpEnabled);
    setChecked(g->dictation, v.dictationEnabled);
    g->languages = dictationlanguages::choices(v.dictationLanguage);
    showLanguages(false);
    for (size_t i = 0; i < g->languages.size(); ++i)
        if (!_wcsicmp(g->languages[i].tag.c_str(), v.dictationLanguage.c_str()))
            SendMessageW(g->dictationLanguage, CB_SETCURSEL, i, 0);
    setChecked(g->camera, v.cameraEnabled);
    setChecked(g->syncEnabled, v.syncEnabled);
    SetWindowTextW(g->syncFolder, v.syncFolder.c_str());
    updateBaseUrlCue();
}

inline std::wstring languageTag() {
    auto text = ai::trim(windowText(g->dictationLanguage));
    for (const auto& language : g->languages)
        if (!_wcsicmp(language.label.c_str(), text.c_str())) return language.tag;
    return text;
}

inline void updateSpeechPack(bool refresh);

// The installation outlives the Settings HWND. DispatchMessage runs this thread timer
// even after Settings closes, and reopening the window doesn't reset its interval.
inline void CALLBACK checkSpeechPack(HWND, UINT, UINT_PTR id, DWORD) {
    if (id != g_packTimer) return;
    g_install.poll();
    if (g && g->speechPack) updateSpeechPack(true);
    if (!g_install.process) {
        KillTimer(nullptr, g_packTimer);
        g_packTimer = 0;
    }
}

inline void updateSpeechPack(bool refresh) {
    if (g_install.process && !g_packTimer) {
        g_packTimer = SetTimer(nullptr, 0, 1000, checkSpeechPack);
        if (!g_packTimer && g_install.poll()) refresh = true;
    }
    if (refresh) g->availableSpeech = speechpacks::available();
    auto tag = languageTag();
    auto status = [](const wchar_t* label, std::wstring description, bool enabled = false) {
        g->packDescription = std::move(description);
        SetWindowTextW(g->speechPack, label);
        EnableWindow(g->speechPack, enabled);
        InvalidateRect(g->hwnd, nullptr, FALSE);
    };
    using Status = speechpacks::Installation::Status;
    switch (g_install.statusFor(tag, g->availableSpeech)) {
    case Status::Ready: return status(L"Installed", L"Ready for dictation.");
    case Status::Installed: return status(L"Installed", L"Windows confirmed installation.");
    case Status::Installing:
        if (!g_packTimer) return status(L"Check again", L"Automatic status checks are unavailable.", true);
        return status(L"Installing...", L"Installing " + g_install.tag + L" from Windows Update.");
    case Status::RestartRequired: return status(L"Restart needed", L"Restart Windows to finish installation.");
    case Status::Failed: {
        wchar_t error[128]{};
        swprintf_s(error, L"Windows Update failed (0x%08lX).", g_install.result);
        return status(L"Retry install", error, true);
    }
    case Status::Unknown: break;
    }
    if (tag.empty()) return status(L"Default", L"Uses the Windows speech language.");
    if (!g->availableSpeech) return status(L"Retry", L"Could not check Windows speech languages.", true);
    if (dictationlanguages::speechCapability(tag).empty())
        return status(L"Install", L"Select a supported language above.");
    status(L"Install", L"Download from Windows Update as administrator.", true);
}

inline settings::Values collectControls() {
    settings::Values v;
    v.hotkey = windowText(g->hotkey);
    v.clipboardHotkey = windowText(g->clipHotkey);
    v.uninstallKey = windowText(g->uninstallKey);
    v.checkUpdates = checked(g->checkUpdates);
    v.confirmSystemCommands = checked(g->confirmSystem);
    v.snippetKeywords = checked(g->snippetKeywords);
    v.clipboardHistory = checked(g->clipboardHistory);
    v.extensionsEnabled = checked(g->extensions);
    v.quickActionsEnabled = checked(g->quickActions);
    v.aiEnabled = checked(g->aiEnabled);
    v.aiProvider = SendMessageW(g->aiProvider, CB_GETCURSEL, 0, 0) == 1 ? ai::Provider::Anthropic
                                                                       : ai::Provider::OpenAICompatible;
    v.aiModel = windowText(g->aiModel);
    v.aiBaseUrl = windowText(g->aiBaseUrl);
    v.mcpEnabled = checked(g->mcpEnabled);
    v.dictationEnabled = checked(g->dictation);
    v.dictationLanguage = languageTag();
    v.cameraEnabled = checked(g->camera);
    v.syncEnabled = checked(g->syncEnabled);
    v.syncFolder = windowText(g->syncFolder);
    return settings::normalize(v);
}

inline void showPage(int index) {
    if (!g) return;
    g->tabIndex = index;
    if (index == kPageFeatures) updateSpeechPack(true);
    for (int i = 0; i < (int)g->pages.size(); ++i) {
        int show = i == index ? SW_SHOW : SW_HIDE;
        for (const Section& section : g->pages[(size_t)i].sections)
            for (const Row& row : section.rows) {
                for (HWND h : {row.ctl, row.label, row.extra})
                    if (h) ShowWindow(h, show);
                // An error line replaces the row's description only while it has something to say.
                if (row.err) ShowWindow(row.err, i == index && GetWindowTextLengthW(row.err) > 0 ? SW_SHOW : SW_HIDE);
            }
        if (g->pages[(size_t)i].note) ShowWindow(g->pages[(size_t)i].note, show);
    }
    InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline void selectTab(int index) {
    if (!g) return;
    SendMessageW(g->sidebar, LB_SETCURSEL, (WPARAM)index, 0);
    showPage(index);
}

inline int textHeight(HFONT font) {
    HDC dc = GetDC(g->hwnd);
    HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(g->hwnd, dc);
    return tm.tmHeight;
}

inline void layout() {
    if (!g || !g->hwnd || !g->sidebar || !g->ok || !g->cancel) return;
    RECT rc{};
    GetClientRect(g->hwnd, &rc);
    int side = S(kSidebarW);
    MoveWindow(g->sidebar, S(10), S(14), side - S(20), (std::max)(0, (int)rc.bottom - S(28)), TRUE);
    SendMessageW(g->sidebar, LB_SETITEMHEIGHT, 0, S(36));

    int footerTop = (int)rc.bottom - S(kFooterH);
    int buttonW = S(96), buttonH = S(32), right = (int)rc.right - S(32);
    int buttonY = footerTop + (S(kFooterH) - buttonH) / 2;
    MoveWindow(g->cancel, right - buttonW, buttonY, buttonW, buttonH, TRUE);
    MoveWindow(g->ok, right - buttonW * 2 - S(8), buttonY, buttonW, buttonH, TRUE);

    int lh = textHeight(g->font), dh = textHeight(g->smallFont);
    int left = side + S(32), width = (std::max)(S(300), (int)rc.right - left - S(32));
    int fieldH = S(32), inner = S(16);
    for (PageView& page : g->pages) {
        int y = S(68);
        for (Section& section : page.sections) {
            section.header = RECT{left + S(2), y, left + width, y + S(30)};
            y += S(30);
            int top = y;
            for (Row& row : section.rows) {
                row.rc = RECT{left, y, left + width, y + S(kRowH)};
                int cy = y + S(kRowH) / 2;
                if (row.kind == Kind::Toggle) {
                    MoveWindow(row.ctl, left + inner, y + S(4), width - inner * 2, S(kRowH) - S(8), TRUE);
                    y += S(kRowH);
                    continue;
                }
                int edge = left + width - inner;
                RECT f{};
                if (row.extra) {
                    int ew = S(row.extraW);
                    MoveWindow(row.extra, edge - ew, cy - fieldH / 2, ew, fieldH, TRUE);
                    edge -= ew + S(8);
                }
                f = RECT{edge - S(row.ctlW), cy - fieldH / 2, edge, cy - fieldH / 2 + fieldH};
                switch (row.kind) {
                case Kind::Keycap: ui::placeKeycap(row.ctl, f, g->dpi); break;
                case Kind::Combo: ui::placeCombo(row.ctl, f, g->dpi, S(120)); break;
                case Kind::Field: ui::placeField(row.ctl, f, S(10)); break;
                default: MoveWindow(row.ctl, f.left, f.top, f.right - f.left, f.bottom - f.top, TRUE); break;
                }
                int textW = (std::max)(0, (int)f.left - S(20) - (left + inner));
                int textTop = cy - (lh + S(3) + dh) / 2;
                row.titleRc = RECT{left + inner, textTop, left + inner + textW, textTop + lh};
                row.descRc = RECT{left + inner, textTop + lh + S(3), left + inner + textW, textTop + lh + S(3) + dh};
                if (row.label) MoveWindow(row.label, row.titleRc.left, row.titleRc.top, textW, lh, TRUE);
                if (row.err) MoveWindow(row.err, row.descRc.left, row.descRc.top, textW, dh, TRUE);
                y += S(kRowH);
            }
            section.card = RECT{left, top, left + width, y};
            y += S(20);
        }
        if (page.note) MoveWindow(page.note, left + S(2), y - S(8), width, S(40), TRUE);
    }
    InvalidateRect(g->hwnd, nullptr, FALSE);
}

inline void applyFont() {
    if (!g) return;
    for (HFONT f : {g->font, g->smallFont, g->titleFont, g->headerFont, g->iconFont})
        if (f) DeleteObject(f);
    g->font = theme::font(S(14));
    g->smallFont = theme::font(S(12));
    g->titleFont = theme::font(S(22), true, FW_SEMIBOLD);
    g->headerFont = theme::font(S(12), false, FW_SEMIBOLD);
    g->iconFont = CreateFontW(-S(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                              L"Segoe MDL2 Assets");
    for (HWND child : g->all)
        if (child) SendMessageW(child, WM_SETFONT, (WPARAM)g->font, FALSE);
    for (const PageView& page : g->pages) {
        for (const Section& section : page.sections)
            for (const Row& row : section.rows)
                if (row.err) SendMessageW(row.err, WM_SETFONT, (WPARAM)g->smallFont, FALSE);
        if (page.note) SendMessageW(page.note, WM_SETFONT, (WPARAM)g->smallFont, FALSE);
    }
}

inline constexpr UINT kCaptureWin = WM_APP + 2;
inline LRESULT CALLBACK captureProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        if (g && h == g->hotkey && g_hooks.captureWin) g_hooks.captureWin(m == WM_SETFOCUS ? h : nullptr);
        break;
    case kCaptureWin:
        if (GetFocus() == h) SetWindowTextW(h, L"Win");
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        UINT vk = (UINT)w;
        if (vk == VK_ESCAPE && !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000) &&
            !(GetKeyState(VK_SHIFT) & 0x8000)) {
            PostMessageW(GetParent(h), WM_COMMAND, IDCANCEL, 0);
            return 0;
        }
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
        if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;
        std::wstring text = settings::formatHotkey(mods, vk);
        if (!text.empty()) {
            SetWindowTextW(h, text.c_str());
            SendMessageW(h, EM_SETSEL, (WPARAM)text.size(), (LPARAM)text.size());
        }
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

inline void setError(HWND label, const std::wstring& text) {
    if (!label || !g) return;
    SetWindowTextW(label, text.c_str());
    bool onPage = false;
    for (const Section& section : g->pages[(size_t)g->tabIndex].sections)
        for (const Row& row : section.rows) onPage = onPage || row.err == label;
    ShowWindow(label, onPage && !text.empty() ? SW_SHOW : SW_HIDE);
}

inline bool commitSettings() {
    if (!g) return false;
    settings::Values draft = collectControls();
    if (!draft.dictationLanguage.empty() && draft.dictationLanguage != g->loaded.dictationLanguage &&
        (draft.dictationLanguage.find(L'-') == std::wstring::npos || !IsValidLocaleName(draft.dictationLanguage.c_str()))) {
        selectTab(kPageFeatures);
        SetFocus(g->dictationLanguage);
        MessageBoxW(g->hwnd, L"Select a dictation language from the list.", L"NanoCast", MB_ICONINFORMATION);
        return false;
    }
    settings::Issues issues = settings::validate(draft);
    if (issues.ok() && g_hooks.hotkeyFree) {
        if (!draft.hotkey.empty() && !g_hooks.hotkeyFree(draft.hotkey))
            issues.hotkey = L"That hotkey is taken by another app.";
        if (draft.clipboardHistory && !draft.clipboardHotkey.empty() &&
            !g_hooks.hotkeyFree(draft.clipboardHotkey))
            issues.clipboardHotkey = L"That hotkey is taken by another app.";
    }
    if (!issues.ok()) {
        if (!issues.hotkey.empty() || !issues.clipboardHotkey.empty() || !issues.uninstallKey.empty())
            selectTab(kPageHotkeys);
        else
            selectTab(kPageAi);
    }
    setError(g->errHotkey, issues.hotkey);
    setError(g->errClipHotkey, issues.clipboardHotkey);
    setError(g->errUninstall, issues.uninstallKey);
    setError(g->errAiBaseUrl, issues.aiBaseUrl);
    if (!issues.ok()) {
        if (!issues.hotkey.empty()) SetFocus(g->hotkey);
        else if (!issues.clipboardHotkey.empty()) SetFocus(g->clipHotkey);
        else if (!issues.uninstallKey.empty()) SetFocus(g->uninstallKey);
        else SetFocus(g->aiBaseUrl);
        return false;
    }

    bool iniChanged = false;
    if (!g_settingsPath.empty()) {
        bool exists = false;
        std::wstring latest = settings::readText(g_settingsPath, exists);
        std::wstring updated = settings::apply(latest, g->loaded, draft, iniChanged);
        if (iniChanged && !backup::writeFileTextAtomic(g_settingsPath, updated, true)) {
            MessageBoxW(g->hwnd, L"Couldn't write settings.ini.", L"NanoCast", MB_ICONERROR);
            return false;
        }
    }
    bool loginNow = checked(g->startLogin);
    bool loginChanged = loginNow != g->startAtLogin;
    if (loginChanged && g_hooks.setStartAtLogin) {
        g_hooks.setStartAtLogin(loginNow);
        g->startAtLogin = loginNow;
    }
    g->loaded = draft;
    if (iniChanged && g_hooks.applySettings) g_hooks.applySettings();
    return true;
}

inline std::optional<std::wstring> chooseFolder(HWND owner);

inline void paint(HDC dc, const RECT& clip) {
    RECT rc{};
    GetClientRect(g->hwnd, &rc);
    ui::Canvas c(dc, clip, ui::kBg);
    int side = S(kSidebarW);
    c.fill(RECT{0, 0, side, rc.bottom}, ui::kSidebar);
    c.fill(RECT{side - 1, 0, side, rc.bottom}, theme::kDivider);
    int footerTop = (int)rc.bottom - S(kFooterH);
    c.fill(RECT{side, footerTop, rc.right, footerTop + 1}, theme::kDivider);
    if (g->tabIndex < 0 || g->tabIndex >= (int)g->pages.size()) return;
    const PageView& page = g->pages[(size_t)g->tabIndex];
    int left = side + S(32);
    RECT title{left, S(18), rc.right - S(32), S(58)};
    c.text(page.name, -1, title, ui::kText, g->titleFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    for (const Section& section : page.sections) {
        RECT h = section.header;
        h.bottom -= S(8);
        c.text(section.title, -1, h, ui::kSub, g->headerFont, DT_LEFT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
        c.shape(section.card, S(10), ui::kCard, ui::kCardEdge, (std::max)(1, S(1)));
        for (size_t i = 0; i < section.rows.size(); ++i) {
            const Row& row = section.rows[i];
            if (i > 0) c.fill(RECT{row.rc.left + S(16), row.rc.top, row.rc.right - S(16), row.rc.top + 1}, ui::kCardEdge);
            if (row.kind == Kind::Toggle) continue;
            if (row.title)
                c.text(row.title, -1, row.titleRc, ui::kText, g->font, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            const wchar_t* desc = row.ctl == g->speechPack ? g->packDescription.c_str() : row.desc;
            if (desc)
                c.text(desc, -1, row.descRc, ui::kSub, g->smallFont,
                       DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }
    ui::paintFields(c, g->hwnd, g->dpi);
}

inline LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case kLanguageChanged:
        if (g) updateSpeechPack(false);
        return 0;
    case WM_ACTIVATE:
        if (g && LOWORD(w) != WA_INACTIVE && g->tabIndex == kPageFeatures) updateSpeechPack(true);
        break;
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = (MINMAXINFO*)l;
        RECT r{0, 0, S(kClientW) - S(80), S(kClientH)};
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW, g ? g->dpi : 96);
        info->ptMinTrackSize.x = r.right - r.left;
        info->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_DPICHANGED: {
        if (g) {
            g->dpi = HIWORD(w);
            applyFont();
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
        if (g) paint(dc, ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == IDOK) {
            if (commitSettings()) closeRequested();
            return 0;
        }
        if (id == IDCANCEL) {
            closeRequested();
            return 0;
        }
        if (!g) return 0;
        if (id == kDictationLanguage && !g->updatingLanguages) {
            if (HIWORD(w) == CBN_EDITCHANGE) showLanguages(true);
            if (HIWORD(w) == CBN_DROPDOWN) showLanguages(false);
            // CBN_SELCHANGE arrives before the combo updates its edit text.
            if (HIWORD(w) == CBN_EDITCHANGE || HIWORD(w) == CBN_SELCHANGE || HIWORD(w) == CBN_CLOSEUP)
                PostMessageW(h, kLanguageChanged, 0, 0);
            return 0;
        }
        if (id == kSidebarId && HIWORD(w) == LBN_SELCHANGE) {
            int index = (int)SendMessageW(g->sidebar, LB_GETCURSEL, 0, 0);
            if (index >= 0 && index < kPageCount) showPage(index);
            return 0;
        }
        if (HIWORD(w) == BN_CLICKED) {
            switch (id) {
            case kSpeechPack: {
                auto tag = languageTag();
                if (g_install.process || (!g->availableSpeech &&
                    g_install.statusFor(tag, g->availableSpeech) == speechpacks::Installation::Status::Unknown)) {
                    updateSpeechPack(true);
                    return 0;
                }
                if (!IsWindowEnabled(g->speechPack)) return 0;
                DWORD error = g_install.start(h, tag);
                if (error && error != ERROR_CANCELLED)
                    MessageBoxW(h, L"Could not start the Windows speech pack installer.", L"NanoCast", MB_ICONERROR);
                if (g) updateSpeechPack(false);
                return 0;
            }
            case kHotkeyClear:
                SetWindowTextW(g->hotkey, L"");
                SetFocus(g->hotkey);
                return 0;
            case kClipHotkeyClear:
                SetWindowTextW(g->clipHotkey, L"");
                SetFocus(g->clipHotkey);
                return 0;
            case kUninstallClear:
                SetWindowTextW(g->uninstallKey, L"");
                SetFocus(g->uninstallKey);
                return 0;
            case kSetApiKey:
                if (!commitSettings()) return 0;
                if (g_hooks.promptApiKey) g_hooks.promptApiKey();
                return 0;
            case kOpenMcp: {
                std::wstring path = g_dataDir + L"\\mcp.json";
                if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
                    backup::writeFileTextAtomic(path, L"{\n  \"mcpServers\": {}\n}\n", false);
                ShellExecuteW(h, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            }
            case kSyncBrowse: {
                auto chosen = chooseFolder(h);
                if (!chosen) return 0;
                SetWindowTextW(g->syncFolder, chosen->c_str());
                setChecked(g->syncEnabled, true);
                return 0;
            }
            case kOpenIni:
                if (!g_settingsPath.empty())
                    ShellExecuteW(h, L"open", g_settingsPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            case kOpenData:
                if (!g_dataDir.empty()) ShellExecuteW(h, L"open", g_dataDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            case kEditAliases: listeditors::open(h, listeditors::Tab::Aliases); return 0;
            case kEditQuicklinks: listeditors::open(h, listeditors::Tab::Quicklinks); return 0;
            case kShowWelcome:
                if (g_hooks.showWelcome) g_hooks.showWelcome();
                return 0;
            default:
                break;
            }
        }
        if (id == kAiProvider && HIWORD(w) == CBN_SELCHANGE) {
            updateBaseUrlCue();
            return 0;
        }
        return 0;
    }
    case WM_NOTIFY:
        if (g) {
            HWND from = ((NMHDR*)l)->hwndFrom;
            LRESULT r = ui::customDraw(l, from == g->ok || from == g->cancel ? ui::kBg : ui::kCard, g->dpi);
            if (r != -1) return r;
        }
        return 0;
    case WM_DRAWITEM: {
        auto* di = (DRAWITEMSTRUCT*)l;
        if (g && di && di->hwndItem == g->sidebar) {
            const wchar_t* icon = di->itemID < g->pages.size() ? g->pages[di->itemID].icon : nullptr;
            ui::paintListItem(di, ui::kSidebar, g->dpi, g->iconFont, icon);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORLISTBOX:
        if (g && (HWND)l == g->sidebar) {
            SetDCBrushColor((HDC)w, ui::kSidebar);
            return (LRESULT)GetStockObject(DC_BRUSH);
        }
        break;
    case WM_CTLCOLORSTATIC:
        if (g && (HWND)l == g->note) {
            SetTextColor((HDC)w, ui::kSub);
            SetBkColor((HDC)w, ui::kBg);
            SetDCBrushColor((HDC)w, ui::kBg);
            return (LRESULT)GetStockObject(DC_BRUSH);
        }
        break;
    case WM_CLOSE:
        closeRequested();
        return 0;
    case WM_DESTROY: {
        if (!g) return 0;
        State* state = g;
        if (g_hooks.captureWin) g_hooks.captureWin(nullptr);
        g = nullptr;
        for (HFONT f : {state->font, state->smallFont, state->titleFont, state->headerFont, state->iconFont})
            if (f) DeleteObject(f);
        delete state;
        return 0;
    }
    default:
        break;
    }
    if (LRESULT out = 0; g && ui::handle(h, m, w, l, out, g->dpi, ui::kCard)) return out;
    return DefWindowProcW(h, m, w, l);
}

inline HWND addControl(State* state, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
    HWND child = CreateWindowExW(0, cls, text, WS_CHILD | style, 0, 0, 10, 10, state->hwnd, (HMENU)(INT_PTR)id,
                                 GetModuleHandleW(nullptr), nullptr);
    if (child) {
        SendMessageW(child, WM_SETFONT, (WPARAM)state->font, FALSE);
        state->all.push_back(child);
    }
    return child;
}

inline void createControls(State* state) {
    state->sidebar = CreateWindowExW(0, L"LISTBOX", L"Settings pages",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | LBS_NOTIFY | LBS_OWNERDRAWFIXED |
                                         LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                                     0, 0, 10, 10, state->hwnd, (HMENU)(INT_PTR)kSidebarId, GetModuleHandleW(nullptr),
                                     nullptr);
    if (state->sidebar) {
        SendMessageW(state->sidebar, WM_SETFONT, (WPARAM)state->font, FALSE);
        state->all.push_back(state->sidebar);
    }

    const DWORD tab = WS_TABSTOP;
    auto page = [&](const wchar_t* name, const wchar_t* icon) {
        state->pages.push_back(PageView{name, icon, {}, nullptr});
        if (state->sidebar) SendMessageW(state->sidebar, LB_ADDSTRING, 0, (LPARAM)name);
    };
    auto section = [&](const wchar_t* title) { state->pages.back().sections.push_back(Section{title, {}, {}, {}}); };
    auto row = [&](Row r) { state->pages.back().sections.back().rows.push_back(r); };
    auto toggle = [&](int id, const wchar_t* text, const wchar_t* desc) {
        HWND h = addControl(state, L"BUTTON", text, tab | BS_AUTOCHECKBOX, id);
        ui::setDescription(h, desc);
        Row r;
        r.kind = Kind::Toggle;
        r.ctl = h;
        row(r);
        return h;
    };
    auto label = [&](int id, const wchar_t* text) { return addControl(state, L"STATIC", text, SS_LEFT, id); };
    auto edit = [&](int id, const wchar_t* cue) {
        HWND h = addControl(state, L"EDIT", L"", tab | ES_AUTOHSCROLL, id);
        if (h && cue) SendMessageW(h, EM_SETCUEBANNER, TRUE, (LPARAM)cue);
        ui::field(h);
        return h;
    };
    auto button = [&](int id, const wchar_t* text) { return addControl(state, L"BUTTON", text, tab | BS_PUSHBUTTON, id); };
    auto error = [&](int id) {
        HWND h = addControl(state, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, id);
        ui::setTone(h, ui::kToneError);
        if (h) SendMessageW(h, WM_SETFONT, (WPARAM)state->smallFont, FALSE);
        return h;
    };
    // A labelled control: the label static comes first so its mnemonic and screen-reader name reach the control.
    auto fieldRow = [&](Kind kind, HWND lbl, HWND ctl, int ctlW, const wchar_t* desc, HWND extra = nullptr,
                        int extraW = 0, HWND err = nullptr) {
        Row r;
        r.kind = kind;
        r.label = lbl;
        r.ctl = ctl;
        r.ctlW = ctlW;
        r.desc = desc;
        r.extra = extra;
        r.extraW = extraW;
        r.err = err;
        row(r);
    };
    auto buttonRow = [&](const wchar_t* title, const wchar_t* desc, HWND ctl, int ctlW) {
        Row r;
        r.kind = Kind::Button;
        r.title = title;
        r.desc = desc;
        r.ctl = ctl;
        r.ctlW = ctlW;
        row(r);
    };

    page(L"General", L"\xE713");
    section(L"Startup");
    state->startLogin = toggle(kStartLogin, L"&Start at login", L"Open NanoCast in the background when you sign in.");
    state->checkUpdates = toggle(kCheckUpdates, L"&Check for updates automatically",
                                 L"Download a newer release from GitHub (twice a day) and install it on quit or next launch.");
    section(L"Behavior");
    state->confirmSystem = toggle(kConfirmSystem, L"Confirm before &system commands",
                                  L"Ask before Shut Down, Restart, Sign Out and Empty Recycle Bin.");
    state->snippetKeywords = toggle(kSnippetKeywords, L"Expand snippet &keywords while typing",
                                    L"Type a snippet's keyword in any app to paste its text.");
    state->clipboardHistory = toggle(kClipboardHistory, L"&Record clipboard history",
                                     L"Keep what you copy so you can search and paste it later.");
    section(L"Setup");
    state->showWelcome = button(kShowWelcome, L"Show &welcome screen");
    buttonRow(L"Welcome screen", L"Revisit setup for the hotkey, launch at login and importing from Raycast.",
              state->showWelcome, 168);

    // Not ES_READONLY: read-only edits hide the cue banner; captureProc blocks typing instead.
    page(L"Hotkeys", L"\xE765");
    section(L"Shortcuts");
    state->hotkeyLabel = label(kHotkeyLabel, L"&Launcher hotkey");
    state->hotkey = addControl(state, L"EDIT", L"", tab | ES_AUTOHSCROLL, kHotkeyEdit);
    state->hotkeyClear = button(kHotkeyClear, L"Clear");
    state->errHotkey = error(kErrHotkey);
    fieldRow(Kind::Keycap, state->hotkeyLabel, state->hotkey, 210, L"Win alone replaces Start. Ctrl+Esc opens Start.",
             state->hotkeyClear, 68, state->errHotkey);
    state->clipHotkeyLabel = label(kClipHotkeyLabel, L"&Clipboard hotkey");
    state->clipHotkey = addControl(state, L"EDIT", L"", tab | ES_AUTOHSCROLL, kClipHotkeyEdit);
    state->clipHotkeyClear = button(kClipHotkeyClear, L"Clear");
    state->errClipHotkey = error(kErrClipHotkey);
    fieldRow(Kind::Keycap, state->clipHotkeyLabel, state->clipHotkey, 210, L"Opens Clipboard History directly.",
             state->clipHotkeyClear, 68, state->errClipHotkey);
    state->uninstallLabel = label(kUninstallLabel, L"Un&install key");
    state->uninstallKey = addControl(state, L"EDIT", L"", tab | ES_AUTOHSCROLL, kUninstallEdit);
    state->uninstallClear = button(kUninstallClear, L"Clear");
    state->errUninstall = error(kErrUninstall);
    fieldRow(Kind::Keycap, state->uninstallLabel, state->uninstallKey, 210,
             L"Uninstalls the selected app (asks first).", state->uninstallClear, 68, state->errUninstall);

    page(L"Features", L"\xE71D");
    section(L"Commands");
    state->extensions = toggle(kExtensions, L"Enable &Extensions", L"Run installed Raycast extensions.");
    state->quickActions = toggle(kQuickActions, L"Enable &Quick actions",
                                 L"Act on the text selected in the previous app.");
    state->camera = toggle(kCamera, L"Enable &Camera", L"Live webcam preview; take a photo to the clipboard.");
    section(L"Dictation");
    state->dictation = toggle(kDictation, L"Enable &Dictation", L"Speak to type, with Windows speech recognition.");
    state->languageLabel = label(kDictationLanguageLabel, L"&Language");
    state->dictationLanguage = addControl(state, L"COMBOBOX", L"", tab | CBS_DROPDOWN | CBS_AUTOHSCROLL |
        CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL, kDictationLanguage);
    if (state->dictationLanguage) ui::combo(state->dictationLanguage, ui::kCard);
    fieldRow(Kind::Combo, state->languageLabel, state->dictationLanguage, 240,
             L"Search by name or language code.");
    state->speechPack = button(kSpeechPack, L"Install");
    buttonRow(L"Speech pack", nullptr, state->speechPack, 136);

    page(L"AI", L"\xE8F2");
    section(L"Model");
    state->aiEnabled = toggle(kAiEnabled, L"Enable &AI", L"Chat with a model and run AI quick actions.");
    state->providerLabel = label(kAiProviderLabel, L"&Provider");
    state->aiProvider = addControl(state, L"COMBOBOX", L"", tab | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                                   kAiProvider);
    if (state->aiProvider) {
        SendMessageW(state->aiProvider, CB_ADDSTRING, 0, (LPARAM)L"OpenAI-compatible");
        SendMessageW(state->aiProvider, CB_ADDSTRING, 0, (LPARAM)L"Anthropic");
        SendMessageW(state->aiProvider, CB_SETCURSEL, 0, 0);
        ui::combo(state->aiProvider, ui::kCard);
    }
    fieldRow(Kind::Combo, state->providerLabel, state->aiProvider, 240,
             L"Anthropic, or any OpenAI-compatible API.");
    state->modelLabel = label(kAiModelLabel, L"&Model");
    state->aiModel = edit(kAiModel, L"gpt-4o-mini");
    fieldRow(Kind::Field, state->modelLabel, state->aiModel, 240, L"The model name your provider expects.");
    state->baseUrlLabel = label(kAiBaseUrlLabel, L"&Base URL");
    state->aiBaseUrl = edit(kAiBaseUrl, nullptr);
    state->errAiBaseUrl = error(kErrAiBaseUrl);
    fieldRow(Kind::Field, state->baseUrlLabel, state->aiBaseUrl, 300, L"Empty uses the provider's default.", nullptr,
             0, state->errAiBaseUrl);
    state->setApiKey = button(kSetApiKey, L"Set API &key...");
    buttonRow(L"API key", L"Stored encrypted with Windows DPAPI, never in settings.ini.", state->setApiKey, 128);
    section(L"Tools");
    state->mcpEnabled = toggle(kMcpEnabled, L"Enable &MCP servers", L"Servers run only when you connect one.");
    state->openMcp = button(kOpenMcp, L"Open mcp.&json");
    buttonRow(L"Server list", L"mcp.json, in Claude Desktop's mcpServers format.", state->openMcp, 128);

    page(L"Advanced", L"\xE90F");
    section(L"Sync");
    state->syncEnabled = toggle(kSyncEnabled, L"Enable &Sync", L"Keep PCs in step through a synced folder.");
    state->syncFolderLabel = label(kSyncFolderLabel, L"Sync &folder");
    state->syncFolder = edit(kSyncFolder, L"Choose a folder");
    state->syncBrowse = button(kSyncBrowse, L"&Browse...");
    fieldRow(Kind::Field, state->syncFolderLabel, state->syncFolder, 200, L"OneDrive, Dropbox or similar.",
             state->syncBrowse, 92);
    section(L"Files");
    state->openIni = button(kOpenIni, L"Open settings.&ini");
    buttonRow(L"Settings file", L"Every option, with comments that explain it.", state->openIni, 144);
    state->openData = button(kOpenData, L"Open &data folder");
    buttonRow(L"Data folder", L"Snippets, notes, chats and extensions.", state->openData, 144);
    state->editAliases = button(kEditAliases, L"Edit &aliases...");
    buttonRow(L"Aliases", L"Short names for apps and commands.", state->editAliases, 144);
    state->editQuicklinks = button(kEditQuicklinks, L"Edit &quicklinks...");
    buttonRow(L"Quicklinks", L"Links and paths that open from the launcher.", state->editQuicklinks, 144);
    state->note = addControl(state, L"STATIC",
                             L"Favorites, custom commands and per-command hotkeys are edited in settings.ini for now.",
                             SS_LEFT, kAdvancedNote);
    state->pages.back().note = state->note;
    if (state->note) SendMessageW(state->note, WM_SETFONT, (WPARAM)state->smallFont, FALSE);

    // Dialog buttons.
    state->ok = addControl(state, L"BUTTON", L"OK", WS_VISIBLE | tab | BS_DEFPUSHBUTTON, IDOK);
    state->cancel = addControl(state, L"BUTTON", L"Cancel", WS_VISIBLE | tab | BS_PUSHBUTTON, IDCANCEL);
    for (HWND child : {state->hotkey, state->clipHotkey, state->uninstallKey})
        if (child) {
            SetWindowSubclass(child, captureProc, 0, 0);
            ui::keycapField(child, ui::kCard);
        }
    // What an empty field means, matching applySettings in main.cpp.
    if (state->hotkey)
        SendMessageW(state->hotkey, EM_SETCUEBANNER, TRUE, (LPARAM)L"Alt+Space (or Ctrl+Alt+Space if taken)");
    if (state->clipHotkey) SendMessageW(state->clipHotkey, EM_SETCUEBANNER, TRUE, (LPARAM)L"None");
    if (state->uninstallKey) SendMessageW(state->uninstallKey, EM_SETCUEBANNER, TRUE, (LPARAM)L"Off");
}

inline bool ensureWindow() {
    if (g) return true;
    auto* state = new State;
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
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
    applyFont();
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    RECT size{0, 0, S(kClientW), S(kClientH)};
    AdjustWindowRectExForDpi(&size, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW, state->dpi);
    int width = size.right - size.left, height = size.bottom - size.top;
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2;
    state->hwnd = CreateWindowExW(WS_EX_APPWINDOW, kWindowClass, L"NanoCast Settings",
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, width, height, nullptr, nullptr, inst,
                                  nullptr);
    if (!state->hwnd) {
        g = nullptr;
        if (g_classRegistered) {
            UnregisterClassW(kWindowClass, inst);
            g_classRegistered = false;
        }
        for (HFONT f : {state->font, state->smallFont, state->titleFont, state->headerFont, state->iconFont})
            if (f) DeleteObject(f);
        delete state;
        return false;
    }
    ui::frame(state->hwnd);
    createControls(state);
    if (!state->sidebar || !state->startLogin || !state->hotkey || !state->clipHotkey || !state->uninstallKey ||
        !state->checkUpdates || !state->confirmSystem || !state->snippetKeywords || !state->clipboardHistory ||
        !state->extensions || !state->quickActions || !state->aiEnabled || !state->aiProvider || !state->aiModel ||
        !state->aiBaseUrl || !state->setApiKey || !state->mcpEnabled || !state->openMcp || !state->dictation ||
        !state->dictationLanguage || !state->speechPack || !state->camera || !state->syncEnabled || !state->syncFolder ||
        !state->syncBrowse || !state->openIni || !state->openData || !state->showWelcome || !state->note ||
        !state->ok || !state->cancel) {
        DestroyWindow(state->hwnd);
        unregisterIfClosed();
        return false;
    }
    state->startAtLogin = g_hooks.startsAtLogin ? g_hooks.startsAtLogin() : false;
    bool exists = false;
    std::wstring text = settings::readText(g_settingsPath, exists);
    state->loaded = settings::load(text);
    fillControls(state->loaded);
    layout();
    selectTab(kPageGeneral);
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
    SetFocus(g->startLogin);
}

// Let Tab, Enter, Esc and mnemonics behave like a dialog while our window is open; Ctrl+Tab and
// Ctrl+PgDn/PgUp step through the sidebar pages as they did through the old tabs.
inline bool handleMessage(MSG* msg) {
    if (!g || !g->hwnd || !msg) return false;
    HWND target = msg->hwnd;
    if (target != g->hwnd && !IsChild(g->hwnd, target)) return false;
    if ((msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN) && isCaptureEdit(target) &&
        msg->wParam != VK_TAB && msg->wParam != VK_ESCAPE) {
        SendMessageW(target, msg->message, msg->wParam, msg->lParam);
        return true;
    }
    if (msg->message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) &&
        (msg->wParam == VK_TAB || msg->wParam == VK_NEXT || msg->wParam == VK_PRIOR)) {
        bool back = msg->wParam == VK_PRIOR || (msg->wParam == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000));
        selectTab((g->tabIndex + (back ? kPageCount - 1 : 1)) % kPageCount);
        return true;
    }
    if (ui::enterPressesFocusedButton(msg)) return true;
    return IsDialogMessageW(g->hwnd, msg) != 0;
}

// Folder picker shared by Settings > Sync > Browse and the launcher's Set Sync Folder.
inline std::optional<std::wstring> chooseFolder(HWND owner) {
    IFileDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        MessageBoxW(owner, L"Couldn't open the folder dialog.", L"NanoCast", MB_ICONERROR);
        return std::nullopt;
    }
    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options)))
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Choose a synced folder (OneDrive or Dropbox)");
    if (wchar_t oneDrive[MAX_PATH];
        GetEnvironmentVariableW(L"OneDrive", oneDrive, MAX_PATH) > 0 && oneDrive[0] &&
        GetFileAttributesW(oneDrive) != INVALID_FILE_ATTRIBUTES) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(oneDrive, nullptr, IID_PPV_ARGS(&item)))) {
            dialog->SetDefaultFolder(item);
            item->Release();
        }
    }
    std::optional<std::wstring> chosen;
    if (SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) chosen = path;
            CoTaskMemFree(path);
            item->Release();
        }
    }
    dialog->Release();
    return chosen;
}

}  // namespace settingsui
