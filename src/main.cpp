// Tinycast for Windows: a launcher palette in plain Win32 + GDI, for the smallest footprint.
// AGPL-3.0, as a port of Tinycast.
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <atomic>
#include <chrono>
#include <thread>
#include <unordered_map>
#include "calc.h"
#include "clipboard.h"
#include "hotkey.h"
#include "match.h"
#include "ranking.h"

#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "msimg32")
#pragma comment(lib, "shcore")
#pragma comment(lib, "uuid")
#pragma comment(lib, "advapi32")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

struct App {
    std::wstring name, id;
    match::SearchText text;
};

constexpr UINT WM_APPS_INDEXED = WM_APP + 1, WM_TRAY = WM_APP + 2;
constexpr int kWidth = 680, kBar = 56, kRow = 44, kPad = 8, kMaxRows = 8, kIcon = 24;
constexpr COLORREF kBg = RGB(30, 30, 32), kSel = RGB(56, 56, 62), kText = RGB(238, 238, 240), kSub = RGB(140, 140, 148);

static HWND g_wnd, g_edit;
static std::vector<App> g_apps;
// The palette lists apps, or, after the Clipboard History command, the clipboard history.
enum class Mode { Apps, Clipboard };
static Mode g_mode = Mode::Apps;
static bool g_direct;  // opened straight into this mode by its hotkey, so Esc closes rather than goes back
constexpr int kAnswerRow = -1, kClipboardRow = -2;
// Apps mode: indices into g_apps, best first, or kAnswerRow or kClipboardRow. Clipboard mode: into g_clips.
static std::vector<int> g_results;
static std::optional<calc::Result> g_answer;
static const App kClipboardCommand{L"Clipboard History", L"tinycast:clipboard", match::text(L"Clipboard History")};
static clip::History g_clips;
static bool g_clipsOn, g_clipsDirty;
static std::wstring g_clipsPath;
static HWND g_previous;  // what had focus before the palette opened, where a paste lands
constexpr UINT_PTR kSaveTimer = 1, kRetryTimer = 2;
static int g_sel;
static UINT g_dpi;
static HFONT g_barFont, g_rowFont;
static HBRUSH g_bgBrush;
static std::unordered_map<std::wstring, HBITMAP> g_icons;
static std::atomic_bool g_indexing;
static std::wstring g_hotkey;  // as the user wrote it; empty when none could be registered
static ranking::Table g_visits;
static std::wstring g_rankingPath, g_settingsPath, g_query;  // g_query: the current query, folded

static int S(int v) { return MulDiv(v, g_dpi, 96); }

static double now() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// Every installed app, Win32 and Store alike, the way Start lists them.
static std::vector<App>* indexApps() {
    auto apps = new std::vector<App>;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return apps;
    IShellItem* folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(&folder)))) {
        IEnumShellItems* items;
        if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) {
            IShellItem* item;
            while (items->Next(1, &item, nullptr) == S_OK) {
                PWSTR name = nullptr, id = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) &&
                    SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id)))
                    apps->push_back({name, id, match::text(name)});
                CoTaskMemFree(name);
                CoTaskMemFree(id);
                item->Release();
            }
            items->Release();
        }
        folder->Release();
    }
    CoUninitialize();
    return apps;
}

static void startIndexing() {
    if (g_indexing.exchange(true)) return;
    std::thread([] {
        auto apps = indexApps();
        if (!PostMessageW(g_wnd, WM_APPS_INDEXED, 0, (LPARAM)apps)) delete apps;
    }).detach();
}

// shortcut: icons load on the UI thread, at most kMaxRows per keystroke and cached; move off-thread if a slow icon stalls typing.
static HBITMAP iconFor(const std::wstring& id) {
    if (auto it = g_icons.find(id); it != g_icons.end()) return it->second;
    HBITMAP bmp = nullptr;
    IShellItemImageFactory* factory;
    if (SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + id).c_str(), nullptr, IID_PPV_ARGS(&factory)))) {
        factory->GetImage({S(kIcon), S(kIcon)}, SIIGBF_ICONONLY, &bmp);
        factory->Release();
    }
    return g_icons[id] = bmp;
}

static void clearIcons() {
    for (auto& [id, bmp] : g_icons) if (bmp) DeleteObject(bmp);
    g_icons.clear();
}

static void layout() {
    int rows = (int)g_results.size();
    int height = S(kBar) + (rows ? S(kPad) * 2 + rows * S(kRow) : 0);
    SetWindowPos(g_wnd, nullptr, 0, 0, S(kWidth), height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    HDC dc = GetDC(g_edit);
    HGDIOBJ old = SelectObject(dc, g_barFont);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(g_edit, dc);
    MoveWindow(g_edit, S(20), (S(kBar) - tm.tmHeight) / 2, S(kWidth) - S(40), tm.tmHeight, TRUE);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static void applyDpi(UINT dpi) {
    if (dpi == g_dpi) return;
    g_dpi = dpi;
    if (g_barFont) DeleteObject(g_barFont);
    if (g_rowFont) DeleteObject(g_rowFont);
    auto font = [](int px) {
        return CreateFontW(-S(px), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    };
    g_barFont = font(20);
    g_rowFont = font(15);
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_barFont, FALSE);
    clearIcons();
    layout();
}

static void refilter() {
    wchar_t buf[256];
    GetWindowTextW(g_edit, buf, 256);
    std::wstring raw = buf;
    size_t start = raw.find_first_not_of(L" \t\r\n"), end = raw.find_last_not_of(L" \t\r\n");
    std::wstring trimmed = start == std::wstring::npos ? L"" : raw.substr(start, end - start + 1);
    auto query = match::text(trimmed);
    g_query = query.units;
    g_results.clear();
    g_sel = 0;
    if (g_mode == Mode::Clipboard) {
        g_results = clip::search(g_clips, trimmed, kMaxRows);
        layout();
        return;
    }
    g_answer = calc::evaluate(trimmed);
    if (g_answer) g_results.push_back(kAnswerRow);  // an answer leads, as in Tinycast
    if (!query.units.empty()) {
        double t = now();
        std::vector<std::pair<ranking::Candidate, int>> scored;
        auto consider = [&](const App& app, int row) {
            auto o = match::match(query, app.text);
            if (!o || !match::accepts(*o, (int)query.units.size())) return;
            ranking::Candidate c{o->value(), o->exact, app.text.units.starts_with(query.units), {}, 1, &app.name};
            if (auto v = g_visits.find(app.id); v != g_visits.end()) {
                c.frecency = ranking::frecency(v->second.anchor, t);
                c.term = ranking::termHit(ranking::recentTerms(v->second, t), query.units);
            }
            scored.push_back({c, row});
        };
        for (int i = 0; i < (int)g_apps.size(); ++i) consider(g_apps[i], i);
        if (g_clipsOn) consider(kClipboardCommand, kClipboardRow);
        size_t length = query.units.size();
        std::stable_sort(scored.begin(), scored.end(),
                         [&](auto& a, auto& b) { return ranking::compare(a.first, b.first, length) < 0; });
        for (int i = 0; i < (int)scored.size() && g_results.size() < kMaxRows; ++i) g_results.push_back(scored[i].second);
    }
    layout();
}

static void hide() { ShowWindow(g_wnd, SW_HIDE); }

static void enterMode(Mode mode) {
    g_mode = mode;
    SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)(mode == Mode::Apps ? L"Search apps..." : L"Search clipboard..."));
    SetWindowTextW(g_edit, L"");  // EN_CHANGE refilters and sizes
}

static void show(Mode mode) {
    HWND foreground = GetForegroundWindow();
    if (foreground != g_wnd) g_previous = foreground;
    g_direct = mode != Mode::Apps;
    POINT cursor;
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX, dpiY;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    applyDpi(dpiX);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    const RECT& work = mi.rcWork;
    SetWindowPos(g_wnd, HWND_TOPMOST, work.left + (work.right - work.left - S(kWidth)) / 2,
                 work.top + (work.bottom - work.top) / 4, 0, 0, SWP_NOSIZE);
    enterMode(mode);
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
    SetFocus(g_edit);
    if (mode == Mode::Apps) startIndexing();  // picks up apps installed since the last show
}

// `internal` marks the write as Tinycast's own, so capture does not record it a second time.
static void copyText(const std::wstring& text, bool internal = false) {
    static UINT marker = RegisterClipboardFormatW(L"TinycastInternal");
    if (!OpenClipboard(g_wnd)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
        }
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    }
    if (HGLOBAL mem = internal ? GlobalAlloc(GMEM_MOVEABLE, 1) : nullptr)
        if (!SetClipboardData(marker, mem)) GlobalFree(mem);
    CloseClipboard();
}

static void saveClipsSoon() {
    g_clipsDirty = true;
    SetTimer(g_wnd, kSaveTimer, 2000, nullptr);  // one write for a burst of copies
}

static void saveClips() {
    KillTimer(g_wnd, kSaveTimer);
    if (g_clipsDirty && !g_clipsPath.empty()) clip::save(g_clips, g_clipsPath);
    g_clipsDirty = false;
}

// Records the clipboard's text, unless an app marked it as private or it is Tinycast's own write.
static void captureClipboard() {
    static UINT marker = RegisterClipboardFormatW(L"TinycastInternal"),
                // Password managers and Windows' own clipboard history agree on these.
                exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
                ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore"),
                canInclude = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    static int retries;
    if (!g_clipsOn || !IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(marker) ||
        IsClipboardFormatAvailable(exclude) || IsClipboardFormatAvailable(ignore))
        return;
    if (!OpenClipboard(g_wnd)) {  // the copying app may still hold it
        if (retries++ < 5) SetTimer(g_wnd, kRetryTimer, 100, nullptr);
        return;
    }
    retries = 0;
    bool allowed = true;
    if (HANDLE h = GetClipboardData(canInclude)) {
        if (auto p = (const DWORD*)GlobalLock(h)) {
            allowed = GlobalSize(h) < sizeof(DWORD) || *p != 0;
            GlobalUnlock(h);
        }
    }
    std::wstring text;
    if (HANDLE h = allowed ? GetClipboardData(CF_UNICODETEXT) : nullptr) {
        if (auto p = (const wchar_t*)GlobalLock(h)) {
            text.assign(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)));
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    if (g_clips.add(text, now())) saveClipsSoon();
}

static void recordVisit(const std::wstring& id) {
    ranking::visit(g_visits, id, g_query, now());
    if (!g_rankingPath.empty()) ranking::save(g_visits, g_rankingPath);  // a few KB, written after the launch
}

// Enter pastes into the app that had focus; Ctrl+Enter only copies.
static void useClip(int i, bool copyOnly) {
    std::wstring text = g_clips.entries[i].text;
    g_clips.promote(i, now());
    saveClipsSoon();
    copyText(text, true);
    // Hand focus back while Tinycast still owns the foreground, since Windows refuses it once hidden. A paste
    // only goes to the window it was meant for: otherwise the text stays copied and nothing is typed.
    bool back = !copyOnly && IsWindow(g_previous) && SetForegroundWindow(g_previous);
    hide();
    if (!back || GetAncestor(GetForegroundWindow(), GA_ROOTOWNER) != GetAncestor(g_previous, GA_ROOTOWNER)) return;
    INPUT keys[4] = {};
    WORD vk[4] = {VK_CONTROL, 'V', 'V', VK_CONTROL};
    for (int k = 0; k < 4; ++k) {
        keys[k].type = INPUT_KEYBOARD;
        keys[k].ki.wVk = vk[k];
        keys[k].ki.dwFlags = k >= 2 ? KEYEVENTF_KEYUP : 0;
    }
    SendInput(4, keys, sizeof(INPUT));
}

static void launch(int row, bool alternate) {
    if (row < 0 || row >= (int)g_results.size()) return;
    int item = g_results[row];
    if (g_mode == Mode::Clipboard) return useClip(item, alternate);
    if (item == kAnswerRow) {  // the answer: copied ungrouped, so it pastes back as a number
        copyText(g_answer->copy);
        hide();
        return;
    }
    if (item == kClipboardRow) {
        recordVisit(kClipboardCommand.id);
        g_direct = false;
        return enterMode(Mode::Clipboard);
    }
    const App& app = g_apps[item];
    ShellExecuteW(nullptr, nullptr, (L"shell:AppsFolder\\" + app.id).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    recordVisit(app.id);
    hide();
}

static void moveSelection(int delta) {
    int n = (int)g_results.size();
    if (!n) return;
    g_sel = (g_sel + delta + n) % n;
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN) {
        switch (w) {
        case VK_DOWN: moveSelection(1); return 0;
        case VK_UP: moveSelection(-1); return 0;
        case VK_RETURN: launch(g_sel, GetKeyState(VK_CONTROL) < 0); return 0;
        case VK_ESCAPE:  // back out of the clipboard to the launcher, unless its own hotkey opened it
            if (g_mode != Mode::Apps && !g_direct) enterMode(Mode::Apps);
            else hide();
            return 0;
        }
    }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE)) return 0;  // no beep
    if (m == WM_CHAR && w == 0x7F) {  // Ctrl+Backspace: the plain EDIT control inserts a box instead
        DWORD caret;
        SendMessageW(h, EM_GETSEL, 0, (LPARAM)&caret);
        wchar_t buf[256];
        GetWindowTextW(h, buf, 256);
        DWORD start = caret;
        while (start && buf[start - 1] == L' ') --start;
        while (start && buf[start - 1] != L' ') --start;
        SendMessageW(h, EM_SETSEL, start, caret);
        SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L"");
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

static void paint(HDC dc, const RECT& rc) {
    FillRect(dc, &rc, g_bgBrush);
    if (g_results.empty()) return;
    HPEN line = CreatePen(PS_SOLID, 1, kSel);
    HGDIOBJ oldPen = SelectObject(dc, line);
    MoveToEx(dc, 0, S(kBar), nullptr);
    LineTo(dc, rc.right, S(kBar));
    HBRUSH sel = CreateSolidBrush(kSel);
    HPEN selPen = CreatePen(PS_SOLID, 1, kSel);
    SelectObject(dc, g_rowFont);
    SetBkMode(dc, TRANSPARENT);
    HDC iconDc = CreateCompatibleDC(dc);
    for (int i = 0; i < (int)g_results.size(); ++i) {
        int top = S(kBar) + S(kPad) + i * S(kRow);
        if (i == g_sel) {
            SelectObject(dc, sel);
            SelectObject(dc, selPen);
            RoundRect(dc, S(kPad), top, rc.right - S(kPad), top + S(kRow), S(10), S(10));
        }
        RECT name{S(56), top, rc.right - S(120), top + S(kRow)}, kind{rc.right - S(120), top, rc.right - S(20), top + S(kRow)};
        auto text = [&](const std::wstring& title, const wchar_t* detail) {
            SetTextColor(dc, kText);
            DrawTextW(dc, title.c_str(), -1, &name, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            SetTextColor(dc, kSub);
            DrawTextW(dc, detail, -1, &kind, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        };
        if (g_mode == Mode::Clipboard) {
            const clip::Entry& e = g_clips.entries[g_results[i]];
            text(clip::preview(e.text), clip::age(e.copiedAt, now()).c_str());
            continue;
        }
        if (g_results[i] == kClipboardRow) {
            text(kClipboardCommand.name, L"Command");
            continue;
        }
        if (g_results[i] == kAnswerRow) {
            SetTextColor(dc, kSub);
            RECT equals{S(20), top, S(56), top + S(kRow)};
            DrawTextW(dc, L"=", -1, &equals, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
            SetTextColor(dc, kText);
            DrawTextW(dc, g_answer->display.c_str(), -1, &name, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            SetTextColor(dc, kSub);
            DrawTextW(dc, L"Copy answer", -1, &kind, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
            continue;
        }
        const App& app = g_apps[g_results[i]];
        if (HBITMAP icon = iconFor(app.id)) {
            BITMAP bm;
            GetObjectW(icon, sizeof bm, &bm);
            HGDIOBJ old = SelectObject(iconDc, icon);
            BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            AlphaBlend(dc, S(20), top + (S(kRow) - S(kIcon)) / 2, S(kIcon), S(kIcon), iconDc, 0, 0, bm.bmWidth,
                       bm.bmHeight, blend);
            SelectObject(iconDc, old);
        }
        SetTextColor(dc, kText);
        DrawTextW(dc, app.name.c_str(), -1, &name, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SetTextColor(dc, kSub);
        DrawTextW(dc, L"Application", -1, &kind, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
    }
    DeleteDC(iconDc);
    SelectObject(dc, oldPen);
    DeleteObject(line);
    DeleteObject(selPen);
    DeleteObject(sel);
}

// The registry is the only record, so Settings > Apps > Startup and this menu always agree.
static const wchar_t *kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                     *kApprovedKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

static bool startsAtLogin() {
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"Tinycast", RRF_RT_REG_SZ, nullptr, nullptr, nullptr)) return false;
    BYTE approved[12];
    DWORD size = sizeof approved;
    // Settings' Startup page turns an entry off by setting the low bit of this value's first byte.
    return RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, L"Tinycast", RRF_RT_REG_BINARY, nullptr, approved, &size) ||
           !(approved[0] & 1);
}

static void setStartAtLogin(bool on) {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kApprovedKey, L"Tinycast");  // drop a stale "off" from Settings
    if (!on) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"Tinycast");
        return;
    }
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, L"Tinycast", REG_SZ, cmd.c_str(), DWORD((cmd.size() + 1) * sizeof(wchar_t)));
}

static void trayIcon(DWORD action) {  // NIM_ADD, NIM_MODIFY or NIM_DELETE
    NOTIFYICONDATAW nid{sizeof nid};
    nid.hWnd = g_wnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    std::wstring tip = g_hotkey.empty() ? L"Tinycast (no hotkey: click to open)" : L"Tinycast (" + g_hotkey + L")";
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(action, &nid);
}

constexpr int kLauncherHotkey = 1, kClipboardHotkey = 2;  // WM_HOTKEY ids

static bool tryHotkey(const std::wstring& text, int id = kLauncherHotkey) {
    auto key = hotkey::parse(text);
    if (!key || !RegisterHotKey(g_wnd, id, key->mods | MOD_NOREPEAT, key->vk)) return false;
    if (id == kLauncherHotkey) g_hotkey = text;
    return true;
}

static std::wstring hotkeyProblem(const wchar_t* text) {
    return std::wstring(L"The hotkey \"") + text +
           (hotkey::parse(text) ? L"\" is taken by another app.\n" : L"\" in settings.ini is not one Tinycast can read.\n");
}

static std::wstring setting(const wchar_t* key) {
    wchar_t text[64] = L"";
    if (!g_settingsPath.empty()) GetPrivateProfileStringW(L"General", key, L"", text, 64, g_settingsPath.c_str());
    return text;
}

// Reads settings.ini again: the hotkeys, with Alt+Space or else Ctrl+Alt+Space when none is set, and the clipboard.
static void applySettings() {
    static bool listening;
    g_clipsOn = _wcsicmp(setting(L"clipboardHistory").c_str(), L"off") != 0;  // on unless switched off
    if (g_clipsOn != listening)
        listening = g_clipsOn ? AddClipboardFormatListener(g_wnd) : !RemoveClipboardFormatListener(g_wnd);

    UnregisterHotKey(g_wnd, kLauncherHotkey);
    UnregisterHotKey(g_wnd, kClipboardHotkey);
    g_hotkey.clear();
    std::wstring problem, clipKey = setting(L"clipboardHotkey");
    if (g_clipsOn && !clipKey.empty() && !tryHotkey(clipKey, kClipboardHotkey)) problem = hotkeyProblem(clipKey.c_str());
    std::wstring saved = setting(L"hotkey");
    const wchar_t* text = saved.c_str();
    if (*text && !tryHotkey(text)) problem += hotkeyProblem(text);
    // Alt+Space is usually held by Raycast or PowerToys Run; fall back so both can run side by side.
    bool fellBack = *text && g_hotkey.empty();
    if (g_hotkey.empty() && !tryHotkey(L"Alt+Space") && !tryHotkey(L"Ctrl+Alt+Space"))
        problem += L"Alt+Space and Ctrl+Alt+Space are taken by other apps, so there is no hotkey: click the tray icon to "
                   L"open Tinycast.";
    else if (fellBack)
        problem += L"Using " + g_hotkey + L" for now.";
    trayIcon(NIM_MODIFY);
    if (!problem.empty())
        MessageBoxW(nullptr, (problem + L"\n\nChange it with Edit settings in the tray menu.").c_str(), L"Tinycast",
                    MB_ICONWARNING);
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (m == taskbarCreated) {  // Explorer restarted and dropped our tray icon
        trayIcon(NIM_ADD);
        return 0;
    }
    switch (m) {
    case WM_HOTKEY: {
        Mode mode = w == kClipboardHotkey ? Mode::Clipboard : Mode::Apps;
        IsWindowVisible(h) && g_mode == mode ? hide() : show(mode);
        return 0;
    }
    case WM_CLIPBOARDUPDATE:
        captureClipboard();
        return 0;
    case WM_TIMER:
        if (w == kSaveTimer) saveClips();
        if (w == kRetryTimer) {
            KillTimer(h, kRetryTimer);
            captureClipboard();
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) hide();
        return 0;
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE) refilter();
        if (LOWORD(w) == 2) DestroyWindow(h);  // tray "Quit"
        if (LOWORD(w) == 3) setStartAtLogin(!startsAtLogin());
        if (LOWORD(w) == 4) ShellExecuteW(nullptr, L"open", g_settingsPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (LOWORD(w) == 5) applySettings();
        if (LOWORD(w) == 6) {  // tray "Clear clipboard history": erased from disk at once, not on the save timer
            g_clips.entries.clear();
            g_clipsDirty = true;
            saveClips();
        }
        return 0;
    case WM_APPS_INDEXED: {
        auto apps = (std::vector<App>*)l;
        g_apps = std::move(*apps);
        delete apps;
        g_indexing = false;
        if (IsWindowVisible(h)) refilter();
        return 0;
    }
    case WM_TRAY:
        if (l == WM_LBUTTONUP) show(Mode::Apps);
        if (l == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING | (startsAtLogin() ? MF_CHECKED : 0), 3, L"Start at login");
            AppendMenuW(menu, MF_STRING | (g_clips.entries.empty() ? MF_GRAYED : 0), 6, L"Clear clipboard history");
            AppendMenuW(menu, MF_STRING | (g_settingsPath.empty() ? MF_GRAYED : 0), 4, L"Edit settings");
            AppendMenuW(menu, MF_STRING, 5, L"Reload settings");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 2, L"Quit Tinycast");
            POINT p;
            GetCursorPos(&p);
            SetForegroundWindow(h);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr);
            DestroyMenu(menu);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        int y = GET_Y_LPARAM(l) - S(kBar) - S(kPad);
        if (y >= 0) launch(y / S(kRow), false);
        return 0;
    }
    case WM_DPICHANGED:
        applyDpi(HIWORD(w));
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, kText);
        SetBkColor((HDC)w, kBg);
        return (LRESULT)g_bgBrush;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        paint(mem, rc);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ENDSESSION:  // sign-out and shutdown end the process without WM_DESTROY
        if (w) saveClips();
        return 0;
    case WM_DESTROY:
        saveClips();  // a copy from the last two seconds is still only in memory
        trayIcon(NIM_DELETE);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    CreateMutexW(nullptr, TRUE, L"TinycastWin.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;

    // Roaming AppData, not a cache: relearning a ranking takes weeks of use.
    if (wchar_t appData[MAX_PATH]; GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH) - 1u < MAX_PATH - 1u) {
        std::wstring dir = std::wstring(appData) + L"\\Tinycast";
        CreateDirectoryW(dir.c_str(), nullptr);
        g_rankingPath = dir + L"\\launcher-ranking.tsv";
        g_visits = ranking::load(g_rankingPath, now());
        g_clipsPath = dir + L"\\clipboard.bin";
        g_clips = clip::load(g_clipsPath);
        g_settingsPath = dir + L"\\settings.ini";
        // A first-run template, so Edit settings opens something that explains itself. Never overwrites.
        if (FILE* f; !_wfopen_s(&f, g_settingsPath.c_str(), L"wx")) {
            fputs("; Tinycast settings. After editing, choose Reload settings in the tray menu.\n"
                  "[General]\n"
                  "; The key that opens Tinycast: modifiers Ctrl, Alt, Shift, Win, then one key such as a letter,\n"
                  "; digit, F1-F24, Space, Tab, Enter, Esc, Up, or a character like `. Unset: Alt+Space, or\n"
                  "; Ctrl+Alt+Space when another app holds Alt+Space.\n"
                  "; hotkey=Ctrl+Shift+Space\n"
                  "; A key that opens Clipboard History directly. Unset: open it from the launcher.\n"
                  "; clipboardHotkey=Alt+Shift+V\n"
                  "; off stops recording copies; what was kept stays until Clear clipboard history.\n"
                  "; clipboardHistory=off\n",
                  f);
            fclose(f);
        }
    }

    g_bgBrush = CreateSolidBrush(kBg);
    WNDCLASSW wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"TinycastPalette";
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"Tinycast", WS_POPUP | WS_CLIPCHILDREN,
                            0, 0, kWidth, kBar, nullptr, nullptr, inst, nullptr);
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, g_wnd,
                             (HMENU)1, inst, nullptr);
    SetWindowSubclass(g_edit, editProc, 0, 0);
    SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search apps...");
    SendMessageW(g_edit, EM_LIMITTEXT, 255, 0);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_wnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    DwmSetWindowAttribute(g_wnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
    DwmSetWindowAttribute(g_wnd, DWMWA_TRANSITIONS_FORCEDISABLED, &dark, sizeof dark);  // appear instantly, no fade
    applyDpi(GetDpiForWindow(g_wnd));

    trayIcon(NIM_ADD);
    applySettings();
    if (startsAtLogin()) setStartAtLogin(true);  // follow the exe if it moved
    startIndexing();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
