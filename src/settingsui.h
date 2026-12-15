// Settings window: a dark Win32 tabbed dialog that edits settings.ini in place through settings.h.
// Created on first use and destroyed on close, like Notes and AI Chat. AGPL-3.0, as Tinycast.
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
#include "settings.h"
#include "theme.h"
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

inline constexpr COLORREF kBg = theme::kBg, kText = theme::kText, kSub = theme::kSub,
                          kFieldBg = theme::kFieldBg, kError = RGB(255, 140, 120);
inline constexpr const wchar_t* kWindowClass = L"TinycastSettings";

enum : int {
    kTabId = 100,
    kPageBg = 99,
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
    kAiBaseUrlCue = 130,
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
};

struct Hooks {
    std::function<bool()> startsAtLogin;
    std::function<void(bool)> setStartAtLogin;
    std::function<void()> applySettings;
    std::function<void()> promptApiKey;
    std::function<bool(const std::wstring&)> hotkeyFree;
};

struct State {
    HWND hwnd = nullptr, tab = nullptr, pageBg = nullptr;
    HWND startLogin = nullptr, hotkeyLabel = nullptr, hotkey = nullptr, hotkeyClear = nullptr;
    HWND clipHotkeyLabel = nullptr, clipHotkey = nullptr, clipHotkeyClear = nullptr;
    HWND uninstallLabel = nullptr, uninstallKey = nullptr, uninstallClear = nullptr;
    HWND checkUpdates = nullptr, confirmSystem = nullptr, snippetKeywords = nullptr, clipboardHistory = nullptr;
    HWND errHotkey = nullptr, errClipHotkey = nullptr, errUninstall = nullptr;
    HWND extensions = nullptr, quickActions = nullptr, aiEnabled = nullptr, providerLabel = nullptr;
    HWND aiProvider = nullptr, modelLabel = nullptr, aiModel = nullptr, baseUrlLabel = nullptr, aiBaseUrl = nullptr,
         setApiKey = nullptr, errAiBaseUrl = nullptr, mcpEnabled = nullptr, openMcp = nullptr, dictation = nullptr,
         languageLabel = nullptr,
         dictationLanguage = nullptr, camera = nullptr, syncEnabled = nullptr, syncFolder = nullptr, syncBrowse = nullptr;
    HWND openIni = nullptr, openData = nullptr, editAliases = nullptr, editQuicklinks = nullptr, note = nullptr, ok = nullptr, cancel = nullptr;
    HBRUSH bgBrush = nullptr, fieldBrush = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    int tabIndex = 0;
    bool startAtLogin = false;
    settings::Values loaded;
    std::vector<HWND> general, features, advanced, all;
};

inline State* g = nullptr;
inline bool g_classRegistered = false;
inline std::wstring g_settingsPath, g_dataDir;
inline Hooks g_hooks;

inline void configure(const std::wstring& settingsPath, const std::wstring& dataDir, Hooks hooks) {
    g_settingsPath = settingsPath;
    g_dataDir = dataDir;
    g_hooks = std::move(hooks);
}

inline int S(int v) { return MulDiv(v, (int)(g ? g->dpi : 96), 96); }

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

inline bool isErrorId(int id) {
    return id == kErrHotkey || id == kErrClipHotkey || id == kErrUninstall || id == kErrAiBaseUrl;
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
}

inline void updateBaseUrlCue() {
    if (!g || !g->aiBaseUrl || !g->aiProvider) return;
    int sel = (int)SendMessageW(g->aiProvider, CB_GETCURSEL, 0, 0);
    ai::Provider provider = sel == 1 ? ai::Provider::Anthropic : ai::Provider::OpenAICompatible;
    std::wstring cue = ai::defaultBaseUrl(provider);
    SendMessageW(g->aiBaseUrl, EM_SETCUEBANNER, TRUE, (LPARAM)cue.c_str());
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
    SetWindowTextW(g->dictationLanguage, v.dictationLanguage.c_str());
    setChecked(g->camera, v.cameraEnabled);
    setChecked(g->syncEnabled, v.syncEnabled);
    SetWindowTextW(g->syncFolder, v.syncFolder.c_str());
    updateBaseUrlCue();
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
    v.dictationLanguage = windowText(g->dictationLanguage);
    v.cameraEnabled = checked(g->camera);
    v.syncEnabled = checked(g->syncEnabled);
    v.syncFolder = windowText(g->syncFolder);
    return settings::normalize(v);
}

inline void showPage(int index) {
    if (!g) return;
    g->tabIndex = index;
    for (int i = 0; i < 3; ++i) {
        const auto& page = i == 0 ? g->general : i == 1 ? g->features : g->advanced;
        for (HWND child : page)
            if (child) ShowWindow(child, i == index ? SW_SHOW : SW_HIDE);
    }
}

inline void selectTab(int index) {
    if (!g) return;
    SendMessageW(g->tab, TCM_SETCURSEL, index, 0);
    showPage(index);
}

inline void layout() {
    if (!g || !g->hwnd || !g->tab || !g->ok || !g->cancel) return;
    RECT rc{};
    GetClientRect(g->hwnd, &rc);
    int margin = S(12), bottom = S(52), buttonH = S(28), buttonW = S(88), gap = S(8);
    MoveWindow(g->tab, margin, margin, (std::max)(0, (int)rc.right - margin * 2),
               (std::max)(0, (int)rc.bottom - margin - bottom), TRUE);

    int cancelX = (int)rc.right - margin - buttonW;
    int okX = cancelX - gap - buttonW;
    int buttonY = (int)rc.bottom - S(16) - buttonH;
    MoveWindow(g->ok, okX, buttonY, buttonW, buttonH, TRUE);
    MoveWindow(g->cancel, cancelX, buttonY, buttonW, buttonH, TRUE);

    RECT tabRect{};
    GetWindowRect(g->tab, &tabRect);
    MapWindowPoints(nullptr, g->hwnd, (POINT*)&tabRect, 2);
    RECT page = tabRect;
    SendMessageW(g->tab, TCM_ADJUSTRECT, FALSE, (LPARAM)&page);
    if (g->pageBg)
        MoveWindow(g->pageBg, page.left, page.top, page.right - page.left, page.bottom - page.top, TRUE);
    int left = page.left + S(16), top = page.top + S(14);
    int pageW = (std::max)(S(200), (int)(page.right - page.left) - S(32));  // pixels
    auto place = [&](HWND h, int x, int y, int w, int hgt) {
        if (h) MoveWindow(h, left + S(x), top + S(y), S(w), S(hgt), TRUE);
    };

    // General page.
    place(g->startLogin, 0, 0, 360, 24);
    place(g->hotkeyLabel, 0, 38, 192, 20);
    place(g->hotkey, 196, 34, 250, 24);
    place(g->hotkeyClear, 454, 34, 64, 24);
    place(g->errHotkey, 196, 60, 380, 16);
    place(g->clipHotkeyLabel, 0, 86, 192, 20);
    place(g->clipHotkey, 196, 82, 250, 24);
    place(g->clipHotkeyClear, 454, 82, 64, 24);
    place(g->errClipHotkey, 196, 108, 380, 16);
    place(g->uninstallLabel, 0, 134, 192, 20);
    place(g->uninstallKey, 196, 130, 250, 24);
    place(g->uninstallClear, 454, 130, 64, 24);
    place(g->errUninstall, 196, 156, 380, 16);
    place(g->checkUpdates, 0, 186, 420, 22);
    place(g->confirmSystem, 0, 216, 460, 22);
    place(g->snippetKeywords, 0, 246, 460, 22);
    place(g->clipboardHistory, 0, 276, 460, 22);

    // Features page.
    place(g->extensions, 0, 0, 460, 22);
    place(g->quickActions, 0, 28, 460, 22);
    place(g->aiEnabled, 0, 56, 460, 22);
    place(g->providerLabel, 20, 90, 100, 20);
    place(g->aiProvider, 126, 86, 230, 120);
    place(g->modelLabel, 20, 122, 100, 20);
    place(g->aiModel, 126, 118, 320, 24);
    place(g->baseUrlLabel, 20, 154, 100, 20);
    place(g->aiBaseUrl, 126, 150, 340, 24);
    place(g->setApiKey, 126, 180, 128, 26);
    place(g->errAiBaseUrl, 126, 208, 360, 16);
    place(g->mcpEnabled, 0, 238, 232, 22);
    place(g->openMcp, 244, 234, 124, 26);
    place(g->dictation, 0, 272, 460, 22);
    place(g->languageLabel, 20, 306, 100, 20);
    place(g->dictationLanguage, 126, 302, 180, 24);
    place(g->camera, 0, 338, 460, 22);
    place(g->syncEnabled, 0, 368, 460, 22);
    {
        int folderX = left + S(20), folderY = top + S(398);
        int browseW = S(108);
        int folderW = (std::max)(S(160), (int)(page.right - page.left) - S(32) - S(20) - S(8) - browseW);
        MoveWindow(g->syncFolder, folderX, folderY, folderW, S(24), TRUE);
        MoveWindow(g->syncBrowse, folderX + folderW + S(8), folderY, browseW, S(24), TRUE);
    }

    // Advanced page.
    place(g->openIni, 0, 0, 180, 28);
    place(g->openData, 0, 38, 180, 28);
    place(g->editAliases, 0, 76, 180, 28);
    place(g->editQuicklinks, 0, 114, 180, 28);
    MoveWindow(g->note, left, top + S(160), (std::max)(S(260), pageW), S(60), TRUE);
}

inline void applyFont() {
    if (!g) return;
    if (g->font) DeleteObject(g->font);
    g->font = CreateFontW(-MulDiv(9, (int)g->dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                          CLEARTYPE_QUALITY, 0, theme::uiFace());
    for (HWND child : g->all)
        if (child) SendMessageW(child, WM_SETFONT, (WPARAM)g->font, FALSE);
}

inline LRESULT CALLBACK captureProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    switch (m) {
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
    if (!label) return;
    SetWindowTextW(label, text.c_str());
}

inline bool commitSettings() {
    if (!g) return false;
    settings::Values draft = collectControls();
    settings::Issues issues = settings::validate(draft);
    if (issues.ok() && g_hooks.hotkeyFree) {
        if (!draft.hotkey.empty() && !g_hooks.hotkeyFree(draft.hotkey))
            issues.hotkey = L"That hotkey is taken by another app.";
        if (draft.clipboardHistory && !draft.clipboardHotkey.empty() &&
            !g_hooks.hotkeyFree(draft.clipboardHotkey))
            issues.clipboardHotkey = L"That hotkey is taken by another app.";
    }
    setError(g->errHotkey, issues.hotkey);
    setError(g->errClipHotkey, issues.clipboardHotkey);
    setError(g->errUninstall, issues.uninstallKey);
    setError(g->errAiBaseUrl, issues.aiBaseUrl);
    if (!issues.ok()) {
        if (!issues.hotkey.empty()) {
            selectTab(0);
            SetFocus(g->hotkey);
        } else if (!issues.clipboardHotkey.empty()) {
            selectTab(0);
            SetFocus(g->clipHotkey);
        } else if (!issues.uninstallKey.empty()) {
            selectTab(0);
            SetFocus(g->uninstallKey);
        } else {
            selectTab(1);
            SetFocus(g->aiBaseUrl);
        }
        return false;
    }

    bool iniChanged = false;
    if (!g_settingsPath.empty()) {
        bool exists = false;
        std::wstring latest = settings::readText(g_settingsPath, exists);
        std::wstring updated = settings::apply(latest, g->loaded, draft, iniChanged);
        if (iniChanged && !backup::writeFileTextAtomic(g_settingsPath, updated, true)) {
            MessageBoxW(g->hwnd, L"Couldn't write settings.ini.", L"Tinycast", MB_ICONERROR);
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

inline LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = (MINMAXINFO*)l;
        info->ptMinTrackSize.x = S(660);
        info->ptMinTrackSize.y = S(620);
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
        if (HIWORD(w) == BN_CLICKED) {
            switch (id) {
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
    case WM_NOTIFY: {
        auto* hdr = (NMHDR*)l;
        if (g && hdr && hdr->idFrom == kTabId && hdr->code == TCN_SELCHANGE) {
            int index = (int)SendMessageW(g->tab, TCM_GETCURSEL, 0, 0);
            if (index >= 0 && index < 3) showPage(index);
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        if (g) {
            int id = GetDlgCtrlID((HWND)l);
            SetTextColor(dc, isErrorId(id) ? kError : (id == kAdvancedNote ? kSub : kText));
            SetBkColor(dc, kBg);
            return (LRESULT)g->bgBrush;
        }
        break;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)w;
        if (g) {
            SetTextColor(dc, kText);
            SetBkColor(dc, kFieldBg);
            return (LRESULT)g->fieldBrush;
        }
        break;
    }
    case WM_CTLCOLORBTN:
        if (g) {
            HDC dc = (HDC)w;
            SetTextColor(dc, kText);
            SetBkColor(dc, kBg);
            return (LRESULT)g->bgBrush;
        }
        break;
    case WM_CLOSE:
        closeRequested();
        return 0;
    case WM_DESTROY: {
        if (!g) return 0;
        State* state = g;
        g = nullptr;
        if (state->font) DeleteObject(state->font);
        if (state->bgBrush) DeleteObject(state->bgBrush);
        if (state->fieldBrush) DeleteObject(state->fieldBrush);
        delete state;
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

inline HWND addControl(State* state, const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle, int id,
                       std::vector<HWND>& page) {
    HWND child = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, state->hwnd,
                                 (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (child) {
        SendMessageW(child, WM_SETFONT, (WPARAM)state->font, FALSE);
        // Themed checkboxes draw their label in the theme's dark text and ignore WM_CTLCOLORSTATIC.
        if ((style & BS_TYPEMASK) == BS_AUTOCHECKBOX) SetWindowTheme(child, L"", L"");
        page.push_back(child);
        state->all.push_back(child);
    }
    return child;
}

inline void createControls(State* state) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    state->tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS, 0, 0, 10,
                                 10, state->hwnd, (HMENU)(INT_PTR)kTabId, inst, nullptr);
    int tabIndex = 0;
    for (const wchar_t* label : {L"General", L"Features", L"Advanced"}) {
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = (LPWSTR)label;
        SendMessageW(state->tab, TCM_INSERTITEMW, (WPARAM)tabIndex++, (LPARAM)&item);
    }
    if (state->tab) {
        SendMessageW(state->tab, WM_SETFONT, (WPARAM)state->font, FALSE);
        state->all.push_back(state->tab);
    }
    // Covers the tab's light display area with the app background; page controls sit above it.
    state->pageBg = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 10, 10, state->hwnd,
                                    (HMENU)(INT_PTR)kPageBg, inst, nullptr);
    state->all.push_back(state->pageBg);

    const DWORD editStyle = WS_TABSTOP | ES_AUTOHSCROLL;
    // Not ES_READONLY: read-only edits hide the cue banner; captureProc blocks typing instead.
    const DWORD captureStyle = WS_TABSTOP | ES_AUTOHSCROLL;
    const DWORD checkStyle = WS_TABSTOP | BS_AUTOCHECKBOX;
    const DWORD buttonStyle = WS_TABSTOP | BS_PUSHBUTTON;

    // General page: labels and their fields are created in tab order, then checkboxes.
    state->startLogin = addControl(state, L"BUTTON", L"&Start at login", checkStyle, 0, kStartLogin, state->general);
    state->hotkeyLabel = addControl(state, L"STATIC", L"&Launcher hotkey:", SS_LEFT, 0, kHotkeyLabel, state->general);
    state->hotkey = addControl(state, L"EDIT", L"", captureStyle, WS_EX_CLIENTEDGE, kHotkeyEdit, state->general);
    state->hotkeyClear = addControl(state, L"BUTTON", L"Clear", buttonStyle, 0, kHotkeyClear, state->general);
    state->clipHotkeyLabel =
        addControl(state, L"STATIC", L"&Clipboard hotkey:", SS_LEFT, 0, kClipHotkeyLabel, state->general);
    state->clipHotkey =
        addControl(state, L"EDIT", L"", captureStyle, WS_EX_CLIENTEDGE, kClipHotkeyEdit, state->general);
    state->clipHotkeyClear =
        addControl(state, L"BUTTON", L"Clear", buttonStyle, 0, kClipHotkeyClear, state->general);
    state->uninstallLabel =
        addControl(state, L"STATIC", L"Un&install key:", SS_LEFT, 0, kUninstallLabel, state->general);
    state->uninstallKey =
        addControl(state, L"EDIT", L"", captureStyle, WS_EX_CLIENTEDGE, kUninstallEdit, state->general);
    state->uninstallClear =
        addControl(state, L"BUTTON", L"Clear", buttonStyle, 0, kUninstallClear, state->general);
    state->checkUpdates = addControl(state, L"BUTTON", L"&Check for updates automatically", checkStyle, 0, kCheckUpdates,
                                     state->general);
    state->confirmSystem = addControl(state, L"BUTTON", L"Confirm before &system commands", checkStyle, 0,
                                      kConfirmSystem, state->general);
    state->snippetKeywords = addControl(state, L"BUTTON", L"Expand snippet &keywords while typing", checkStyle, 0,
                                        kSnippetKeywords, state->general);
    state->clipboardHistory = addControl(state, L"BUTTON", L"&Record clipboard history", checkStyle, 0,
                                         kClipboardHistory, state->general);
    state->errHotkey = addControl(state, L"STATIC", L"", SS_LEFT, 0, kErrHotkey, state->general);
    state->errClipHotkey = addControl(state, L"STATIC", L"", SS_LEFT, 0, kErrClipHotkey, state->general);
    state->errUninstall = addControl(state, L"STATIC", L"", SS_LEFT, 0, kErrUninstall, state->general);

    // Features page.
    state->extensions = addControl(state, L"BUTTON", L"Enable &Extensions", checkStyle, 0, kExtensions,
                                   state->features);
    state->quickActions = addControl(state, L"BUTTON", L"Enable &Quick actions", checkStyle, 0, kQuickActions,
                                     state->features);
    state->aiEnabled = addControl(state, L"BUTTON", L"Enable &AI", checkStyle, 0, kAiEnabled, state->features);
    state->providerLabel = addControl(state, L"STATIC", L"&Provider:", SS_LEFT, 0, kAiProviderLabel, state->features);
    state->aiProvider = addControl(state, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, WS_EX_CLIENTEDGE,
                                   kAiProvider, state->features);
    if (state->aiProvider) {
        SendMessageW(state->aiProvider, CB_ADDSTRING, 0, (LPARAM)L"OpenAI-compatible");
        SendMessageW(state->aiProvider, CB_ADDSTRING, 0, (LPARAM)L"Anthropic");
        SendMessageW(state->aiProvider, CB_SETCURSEL, 0, 0);
    }
    state->modelLabel = addControl(state, L"STATIC", L"&Model:", SS_LEFT, 0, kAiModelLabel, state->features);
    state->aiModel = addControl(state, L"EDIT", L"", editStyle, WS_EX_CLIENTEDGE, kAiModel, state->features);
    if (state->aiModel) SendMessageW(state->aiModel, EM_SETCUEBANNER, TRUE, (LPARAM)L"gpt-4o-mini");
    state->baseUrlLabel = addControl(state, L"STATIC", L"&Base URL:", SS_LEFT, 0, kAiBaseUrlLabel, state->features);
    state->aiBaseUrl = addControl(state, L"EDIT", L"", editStyle, WS_EX_CLIENTEDGE, kAiBaseUrl, state->features);
    state->setApiKey =
        addControl(state, L"BUTTON", L"Set API &key...", buttonStyle, 0, kSetApiKey, state->features);
    state->errAiBaseUrl = addControl(state, L"STATIC", L"", SS_LEFT, 0, kErrAiBaseUrl, state->features);
    state->mcpEnabled =
        addControl(state, L"BUTTON", L"Enable &MCP servers", checkStyle, 0, kMcpEnabled, state->features);
    state->openMcp =
        addControl(state, L"BUTTON", L"Open mcp.&json", buttonStyle, 0, kOpenMcp, state->features);
    state->dictation = addControl(state, L"BUTTON", L"Enable &Dictation", checkStyle, 0, kDictation, state->features);
    state->languageLabel =
        addControl(state, L"STATIC", L"&Language:", SS_LEFT, 0, kDictationLanguageLabel, state->features);
    state->dictationLanguage = addControl(state, L"EDIT", L"", editStyle, WS_EX_CLIENTEDGE, kDictationLanguage,
                                          state->features);
    if (state->dictationLanguage)
        SendMessageW(state->dictationLanguage, EM_SETCUEBANNER, TRUE, (LPARAM)L"Windows speech language, e.g. en-US");
    state->camera = addControl(state, L"BUTTON", L"Enable &Camera", checkStyle, 0, kCamera, state->features);
    state->syncEnabled = addControl(state, L"BUTTON", L"Enable &Sync", checkStyle, 0, kSyncEnabled, state->features);
    state->syncFolder = addControl(state, L"EDIT", L"", editStyle, WS_EX_CLIENTEDGE, kSyncFolder, state->features);
    if (state->syncFolder)
        SendMessageW(state->syncFolder, EM_SETCUEBANNER, TRUE, (LPARAM)L"Choose a synced folder (OneDrive or Dropbox)");
    state->syncBrowse = addControl(state, L"BUTTON", L"&Browse...", buttonStyle, 0, kSyncBrowse, state->features);

    // Advanced page.
    state->openIni =
        addControl(state, L"BUTTON", L"Open settings.&ini", buttonStyle, 0, kOpenIni, state->advanced);
    state->openData =
        addControl(state, L"BUTTON", L"Open &data folder", buttonStyle, 0, kOpenData, state->advanced);
    state->editAliases =
        addControl(state, L"BUTTON", L"Edit &aliases...", buttonStyle, 0, kEditAliases, state->advanced);
    state->editQuicklinks =
        addControl(state, L"BUTTON", L"Edit &quicklinks...", buttonStyle, 0, kEditQuicklinks, state->advanced);
    state->note = addControl(state, L"STATIC",
                             L"Favorites, custom commands and per-command hotkeys are edited in settings.ini for now.",
                             SS_LEFT, 0, kAdvancedNote, state->advanced);

    // Dialog buttons.
    state->ok = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 10,
                                10, state->hwnd, (HMENU)(INT_PTR)IDOK, inst, nullptr);
    state->cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0,
                                    0, 10, 10, state->hwnd, (HMENU)(INT_PTR)IDCANCEL, inst, nullptr);
    for (HWND child : {state->ok, state->cancel})
        if (child) {
            SendMessageW(child, WM_SETFONT, (WPARAM)state->font, FALSE);
            state->all.push_back(child);
        }
    for (HWND child : {state->hotkey, state->clipHotkey, state->uninstallKey})
        if (child) SetWindowSubclass(child, captureProc, 0, 0);
    // What an empty field means, matching applySettings in main.cpp.
    if (state->hotkey)
        SendMessageW(state->hotkey, EM_SETCUEBANNER, TRUE, (LPARAM)L"Alt+Space (or Ctrl+Alt+Space if taken)");
    if (state->clipHotkey) SendMessageW(state->clipHotkey, EM_SETCUEBANNER, TRUE, (LPARAM)L"None");
    if (state->uninstallKey) SendMessageW(state->uninstallKey, EM_SETCUEBANNER, TRUE, (LPARAM)L"Off");
}

inline bool ensureWindow() {
    if (g) return true;
    auto* state = new State;
    state->bgBrush = CreateSolidBrush(kBg);
    state->fieldBrush = CreateSolidBrush(kFieldBg);
    state->dpi = 96;
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    state->dpi = dpiX;
    auto scale = [&](int v) { return MulDiv(v, (int)state->dpi, 96); };
    state->font = CreateFontW(-MulDiv(9, (int)state->dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, theme::uiFace());
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!g_classRegistered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = state->bgBrush;
        wc.lpszClassName = kWindowClass;
        wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
        wc.hIconSm = wc.hIcon;
        if (!RegisterClassExW(&wc)) {
            DeleteObject(state->font);
            DeleteObject(state->bgBrush);
            DeleteObject(state->fieldBrush);
            delete state;
            return false;
        }
        g_classRegistered = true;
    }
    g = state;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    int width = scale(720), height = scale(660);
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2;
    state->hwnd = CreateWindowExW(WS_EX_APPWINDOW, kWindowClass, L"Tinycast Settings", WS_OVERLAPPEDWINDOW, x, y,
                                  width, height, nullptr, nullptr, inst, nullptr);
    if (!state->hwnd) {
        g = nullptr;
        if (g_classRegistered) {
            UnregisterClassW(kWindowClass, inst);
            g_classRegistered = false;
        }
        DeleteObject(state->font);
        DeleteObject(state->bgBrush);
        DeleteObject(state->fieldBrush);
        delete state;
        return false;
    }
    BOOL dark = TRUE;
    DwmSetWindowAttribute(state->hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    createControls(state);
    if (!state->tab || !state->pageBg || !state->startLogin || !state->hotkey || !state->clipHotkey ||
        !state->uninstallKey ||
        !state->checkUpdates || !state->confirmSystem || !state->snippetKeywords || !state->clipboardHistory ||
        !state->extensions || !state->quickActions || !state->aiEnabled || !state->aiProvider || !state->aiModel ||
        !state->aiBaseUrl || !state->setApiKey || !state->mcpEnabled || !state->openMcp || !state->dictation ||
        !state->dictationLanguage || !state->camera || !state->syncEnabled || !state->syncFolder ||
        !state->syncBrowse || !state->openIni || !state->openData || !state->note || !state->ok || !state->cancel) {
        DestroyWindow(state->hwnd);
        unregisterIfClosed();
        return false;
    }
    state->startAtLogin = g_hooks.startsAtLogin ? g_hooks.startsAtLogin() : false;
    bool exists = false;
    std::wstring text = settings::readText(g_settingsPath, exists);
    state->loaded = settings::load(text);
    fillControls(state->loaded);
    showPage(0);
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
    SetFocus(g->startLogin);
}

// Let Tab, Enter, Esc and mnemonics behave like a dialog while our window is open.
inline bool handleMessage(MSG* msg) {
    if (!g || !g->hwnd || !msg) return false;
    HWND target = msg->hwnd;
    if (target != g->hwnd && !IsChild(g->hwnd, target)) return false;
    if ((msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN) && isCaptureEdit(target) &&
        msg->wParam != VK_TAB && msg->wParam != VK_ESCAPE) {
        SendMessageW(target, msg->message, msg->wParam, msg->lParam);
        return true;
    }
    return IsDialogMessageW(g->hwnd, msg) != 0;
}

// Folder picker shared by Settings > Sync > Browse and the launcher's Set Sync Folder.
inline std::optional<std::wstring> chooseFolder(HWND owner) {
    IFileDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        MessageBoxW(owner, L"Couldn't open the folder dialog.", L"Tinycast", MB_ICONERROR);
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
