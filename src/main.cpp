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
#include <climits>
#include <thread>
#include <unordered_map>
#include "actions.h"
#include "bindings.h"
#include "calc.h"
#include "clipboard.h"
#include "hotkey.h"
#include "listview.h"
#include "match.h"
#include "ranking.h"
#include "snippets.h"
#include "userlists.h"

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

struct Row {
    enum class Kind { App, Command, Answer, Clip, Snippet } kind;
    int index;
};

struct RowView {
    std::wstring title, detail;
    HBITMAP icon = nullptr;
    const wchar_t* lead = nullptr;  // glyph in the icon gutter, such as "=" for an answer
};

struct Screen {
    const wchar_t* cue;
    void (*compute)(const std::wstring& trimmed, const match::SearchText& query, std::vector<Row>& out);
    void (*describe)(const Row& row, RowView& view);
    void (*activate)(const Row& row, bool alternate);
};

struct Command {
    std::wstring name, id;
    match::SearchText text;
    // Either a screen it opens (pushed from the launcher, or opened directly by a hotkey), or an action it runs.
    const Screen* screen;
    void (*run)();  // when screen is null; the palette hides first, so the action sees the app the user was in
    bool (*enabled)();
};

[[maybe_unused]] static bool always() { return true; }  // for commands with no switch

constexpr UINT WM_APPS_INDEXED = WM_APP + 1, WM_TRAY = WM_APP + 2;
constexpr int kWidth = 680, kBar = 56, kRow = 44, kPad = 8, kMaxRows = 8, kIcon = 24, kMaxAppRows = 50;
constexpr int kScrollRows = 3;
constexpr COLORREF kBg = RGB(30, 30, 32), kSel = RGB(56, 56, 62), kText = RGB(238, 238, 240), kSub = RGB(140, 140, 148);

static void appsCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void appsDescribe(const Row&, RowView&);
static void appsActivate(const Row&, bool);
static void clipboardCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void clipboardDescribe(const Row&, RowView&);
static void clipboardActivate(const Row&, bool);
static void snippetsCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void snippetsDescribe(const Row&, RowView&);
static void snippetsActivate(const Row&, bool);

static const Screen kAppsScreen{L"Search apps...", appsCompute, appsDescribe, appsActivate};
static const Screen kClipboardScreen{L"Search clipboard...", clipboardCompute, clipboardDescribe, clipboardActivate};
static const Screen kSnippetsScreen{L"Search snippets...", snippetsCompute, snippetsDescribe, snippetsActivate};

static HWND g_wnd, g_edit;
static std::vector<App> g_apps;
static std::vector<Row> g_rows;
static std::vector<const Screen*> g_screens;
static bool g_direct;  // opened straight into this screen by its hotkey, so Esc closes rather than goes back
static bool g_switchingScreen;
static bool g_clipsOn, g_clipsDirty;
static bool clipsEnabled() { return g_clipsOn; }
static const Command kCommands[] = {
    {L"Clipboard History", L"tinycast:clipboard", match::text(L"Clipboard History"), &kClipboardScreen, nullptr, clipsEnabled},
    {L"Search Snippets", L"tinycast:snippets", match::text(L"Search Snippets"), &kSnippetsScreen, nullptr, always},
};
static std::optional<calc::Result> g_answer;
static clip::History g_clips;
static std::wstring g_clipsPath;
static std::vector<snippets::Snippet> g_snippets;
static std::wstring g_snippetsPath;
static bool g_snippetsDirty = true;
static snippets::KeywordMatcher g_snippetKeywords;
static HHOOK g_snippetKeyHook, g_snippetMouseHook;
static HWND g_snippetTarget, g_snippetLastForeground, g_snippetLastFocus;
static int g_snippetPending = -1;
static size_t g_snippetPendingDelete = 0;
static std::optional<std::wstring> g_clipRestoreText;
static DWORD g_clipRestoreSeq;
static bool g_clipRestorePending;
static HWND g_previous;  // what had focus before the palette opened, where a paste lands
constexpr UINT_PTR kSaveTimer = 1, kRetryTimer = 2, kClipRestoreTimer = 3, kSnippetTimer = 4;
static int g_sel, g_scroll;
static UINT g_dpi;
static HFONT g_barFont, g_rowFont;
static HBRUSH g_bgBrush;
static std::unordered_map<std::wstring, HBITMAP> g_icons;
static std::atomic_bool g_indexing;
static std::wstring g_hotkey;  // as the user wrote it; empty when none could be registered
static ranking::Table g_visits;
static std::vector<userlists::Alias> g_aliases;  // [Aliases]
static std::vector<std::wstring> g_favorites;     // [Favorites], listed in order when the query is empty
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
    int rows = listview::visibleCount((int)g_rows.size(), kMaxRows);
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
    if (g_screens.empty()) return;
    wchar_t buf[256];
    GetWindowTextW(g_edit, buf, 256);
    std::wstring raw = buf;
    size_t start = raw.find_first_not_of(L" \t\r\n"), end = raw.find_last_not_of(L" \t\r\n");
    std::wstring trimmed = start == std::wstring::npos ? L"" : raw.substr(start, end - start + 1);
    auto query = match::text(trimmed);
    g_query = query.units;
    g_rows.clear();
    g_sel = 0;
    g_scroll = 0;
    g_screens.back()->compute(trimmed, query, g_rows);
    layout();
}

static void hide() {
    ShowWindow(g_wnd, SW_HIDE);
    if (!g_snippetKeyHook) {  // without keyword expansion, snippets are only needed while the screen is open
        std::vector<snippets::Snippet>().swap(g_snippets);
        std::vector<snippets::KeywordMatcher::Keyword>().swap(g_snippetKeywords.keywords);
        g_snippetsDirty = true;
    }
}

static void enterScreen(const Screen* screen) {
    g_switchingScreen = true;
    SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)screen->cue);
    SetWindowTextW(g_edit, L"");
    g_switchingScreen = false;
    refilter();
}

static void pushScreen(const Screen* screen) {
    g_direct = false;
    g_screens.push_back(screen);
    enterScreen(screen);
}

static void show(const Screen* screen, bool direct) {
    HWND foreground = GetForegroundWindow();
    if (foreground != g_wnd) g_previous = foreground;
    g_direct = direct;
    g_screens.resize(1);
    g_screens[0] = screen;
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
    enterScreen(screen);
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
    SetFocus(g_edit);
    if (screen == &kAppsScreen) startIndexing();  // picks up apps installed since the last show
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

static std::optional<std::wstring> readClipboardText() {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(g_wnd)) return std::nullopt;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    std::optional<std::wstring> text;
    if (h) if (auto p = (const wchar_t*)GlobalLock(h)) {
        text.emplace(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)));
        GlobalUnlock(h);
    }
    CloseClipboard();
    return text;
}

// Upstream lends the clipboard for a paste and restores it afterwards.
// shortcut: only plain-text clipboard contents are restored; snapshot all formats through OLE if images matter.
static void finishClipboardRestore() {
    KillTimer(g_wnd, kClipRestoreTimer);
    if (g_clipRestorePending && g_clipRestoreText && GetClipboardSequenceNumber() == g_clipRestoreSeq)
        copyText(*g_clipRestoreText, true);
    g_clipRestorePending = false;
    g_clipRestoreText.reset();
}

static void copyForPaste(const std::wstring& text, bool restore) {
    if (restore) {
        if (g_clipRestorePending) finishClipboardRestore();
        g_clipRestoreText = readClipboardText();
    }
    copyText(text, true);
    if (restore && g_clipRestoreText) {
        g_clipRestoreSeq = GetClipboardSequenceNumber();
        g_clipRestorePending = true;
        SetTimer(g_wnd, kClipRestoreTimer, 400, nullptr);  // let the target app read it before restoring
    }
}

// Hand focus back while Tinycast still owns the foreground, since Windows refuses it once hidden. A paste only
// goes to the window it was meant for: otherwise the text stays copied and nothing is typed.
static bool pasteInto(HWND target, int leftArrows, int backspaces = 0) {
    bool back = IsWindow(target) && (GetForegroundWindow() == target || SetForegroundWindow(target));
    hide();
    if (!back || GetAncestor(GetForegroundWindow(), GA_ROOTOWNER) != GetAncestor(target, GA_ROOTOWNER)) return false;
    std::vector<INPUT> keys;
    keys.reserve(4 + ((size_t)(leftArrows > 0 ? leftArrows : 0) + (size_t)(backspaces > 0 ? backspaces : 0)) * 2);
    auto key = [&](WORD vk, DWORD flags) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = vk;
        in.ki.dwFlags = flags;
        keys.push_back(in);
    };
    for (int i = 0; i < backspaces; ++i) {
        key(VK_BACK, 0);
        key(VK_BACK, KEYEVENTF_KEYUP);
    }
    key(VK_CONTROL, 0);
    key('V', 0);
    key('V', KEYEVENTF_KEYUP);
    key(VK_CONTROL, KEYEVENTF_KEYUP);
    for (int i = 0; i < leftArrows; ++i) {
        key(VK_LEFT, KEYEVENTF_EXTENDEDKEY);
        key(VK_LEFT, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP);
    }
    SendInput((UINT)keys.size(), keys.data(), sizeof(INPUT));
    return true;
}

// Enter pastes into the app that had focus; Ctrl+Enter only copies.
static void useClip(int i, bool copyOnly) {
    std::wstring text = g_clips.entries[i].text;
    g_clips.promote(i, now());
    saveClipsSoon();
    copyText(text, true);
    if (copyOnly) hide();
    else pasteInto(g_previous, 0);
}

static void appsCompute(const std::wstring& trimmed, const match::SearchText& query, std::vector<Row>& out) {
    g_answer = calc::evaluate(trimmed);
    if (g_answer) out.push_back({Row::Kind::Answer, 0});  // an answer leads, as in Tinycast
    // Aliases and favorites name an app or command; resolved every pass, since g_apps is replaced in the background.
    auto resolveRow = [](const std::wstring& target) -> std::optional<Row> {
        if (int i = userlists::resolve(g_apps, target); i >= 0) return Row{Row::Kind::App, i};
        for (int i = 0; i < (int)std::size(kCommands); ++i)
            if (kCommands[i].enabled() && userlists::matches(kCommands[i], target)) return Row{Row::Kind::Command, i};
        return std::nullopt;
    };
    if (query.units.empty()) {
        for (auto& target : g_favorites)
            if (auto row = resolveRow(target)) out.push_back(*row);
        return;
    }
    std::unordered_map<const std::wstring*, match::SearchText> aliases;  // keyed by the address of the entry's id string; the first listed wins
    for (auto& a : g_aliases)
        if (auto row = resolveRow(a.target)) {
            const std::wstring& id = row->kind == Row::Kind::App ? g_apps[row->index].id : kCommands[row->index].id;
            aliases.try_emplace(&id, match::text(a.name));
        }
    double t = now();
    std::vector<std::pair<ranking::Candidate, Row>> scored;
    auto consider = [&](const std::wstring& name, const std::wstring& id, const match::SearchText& text, Row row) {
        int length = (int)query.units.size();
        auto o = match::match(query, text);
        auto found = aliases.find(&id);
        const match::SearchText* alias = found == aliases.end() ? nullptr : &found->second;
        auto hit = alias ? ranking::aliasHit(alias->units, query.units) : ranking::AliasHit::None;
        // An alias that is neither an exact nor a prefix hit still counts as one more title, as upstream's alternates do.
        std::optional<match::Outcome> alt;
        if (alias && hit == ranking::AliasHit::None) alt = match::match(query, *alias);
        bool titleHit = o && match::accepts(*o, length), altHit = alt && match::accepts(*alt, length);
        if (hit == ranking::AliasHit::None && !titleHit && !altHit) return;
        long long title = (std::max)(o ? o->value() : LLONG_MIN, alt ? alt->value() : LLONG_MIN);
        bool titleExact = (o && o->exact) || (alt && alt->exact);
        bool titlePrefix = text.units.starts_with(query.units) || (alt && alias->units.starts_with(query.units));
        ranking::Candidate c{title, titleExact, titlePrefix, {}, 1, &name, hit, alias != nullptr};
        if (auto v = g_visits.find(id); v != g_visits.end()) {
            c.frecency = ranking::frecency(v->second.anchor, t);
            c.term = ranking::termHit(ranking::recentTerms(v->second, t), query.units);
        }
        scored.push_back({c, row});
    };
    for (int i = 0; i < (int)g_apps.size(); ++i)
        consider(g_apps[i].name, g_apps[i].id, g_apps[i].text, {Row::Kind::App, i});
    int commandIndex = 0;
    for (const Command& command : kCommands) {
        if (command.enabled()) consider(command.name, command.id, command.text, {Row::Kind::Command, commandIndex});
        ++commandIndex;
    }
    size_t length = query.units.size();
    std::stable_sort(scored.begin(), scored.end(),
                     [&](auto& a, auto& b) { return ranking::compare(a.first, b.first, length) < 0; });
    for (int i = 0; i < (int)scored.size() && i < kMaxAppRows; ++i) out.push_back(scored[i].second);
}

static void appsDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    switch (row.kind) {
    case Row::Kind::Answer:
        view.title = g_answer->display;
        view.detail = L"Copy answer";
        view.lead = L"=";
        break;
    case Row::Kind::Command:
        view.title = kCommands[row.index].name;
        view.detail = L"Command";
        break;
    case Row::Kind::App: {
        const App& app = g_apps[row.index];
        view.title = app.name;
        view.detail = L"Application";
        view.icon = iconFor(app.id);
        break;
    }
    case Row::Kind::Clip:
    case Row::Kind::Snippet:
        break;
    }
}

// Hands the foreground back to the app the user was in before running, as a paste does, so actions on
// "the active window" act on theirs rather than on the palette.
static void runCommand(const Command& c) {
    if (IsWindowVisible(g_wnd)) {
        if (IsWindow(g_previous)) SetForegroundWindow(g_previous);
        hide();
    }
    c.run();
}

static void appsActivate(const Row& row, bool) {
    switch (row.kind) {
    case Row::Kind::Answer:  // the answer: copied ungrouped, so it pastes back as a number
        copyText(g_answer->copy);
        hide();
        break;
    case Row::Kind::Command:
        recordVisit(kCommands[row.index].id);
        if (kCommands[row.index].screen) pushScreen(kCommands[row.index].screen);
        else runCommand(kCommands[row.index]);
        break;
    case Row::Kind::App: {
        const App& app = g_apps[row.index];
        ShellExecuteW(nullptr, nullptr, (L"shell:AppsFolder\\" + app.id).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        recordVisit(app.id);
        hide();
        break;
    }
    case Row::Kind::Clip:
    case Row::Kind::Snippet:
        break;
    }
}

static void clipboardCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    auto found = clip::search(g_clips, trimmed, clip::kMaxEntries);
    out.reserve(out.size() + found.size());
    for (int i : found) out.push_back({Row::Kind::Clip, i});
}

static void clipboardDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Clip) return;
    const clip::Entry& entry = g_clips.entries[row.index];
    view.title = clip::preview(entry.text);
    view.detail = clip::age(entry.copiedAt, now());
}

static void clipboardActivate(const Row& row, bool alternate) {
    if (row.kind == Row::Kind::Clip) useClip(row.index, alternate);
}

static std::wstring snippetUUID() {
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) return L"";
    wchar_t buf[40];
    swprintf_s(buf, L"%08lX-%04hX-%04hX-%02X%02X-%02X%02X%02X%02X%02X%02X", g.Data1, g.Data2, g.Data3, g.Data4[0],
               g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

static snippets::Context snippetContext(std::wstring& currentClipboard) {
    snippets::Context ctx;
    if (auto clip = readClipboardText()) {
        currentClipboard = std::move(*clip);
        ctx.clipboardHistory.push_back(currentClipboard);
    }
    for (auto& entry : g_clips.entries)
        if (ctx.clipboardHistory.empty() || ctx.clipboardHistory.back() != std::wstring_view(entry.text))
            ctx.clipboardHistory.push_back(entry.text);
    GetLocalTime(&ctx.now);
    ctx.makeUUID = &snippetUUID;
    return ctx;
}

static void loadSnippets() {
    g_snippets = snippets::load(g_snippetsPath);
    std::vector<snippets::KeywordMatcher::Keyword> keywords;
    for (int i = 0; i < (int)g_snippets.size(); ++i)
        if (!g_snippets[i].keyword.empty()) keywords.emplace_back(i, g_snippets[i].keyword);
    g_snippetKeywords.update(std::move(keywords));
    g_snippetsDirty = false;
}

static void snippetsCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (g_snippetsDirty) loadSnippets();
    for (int i : snippets::search(g_snippets, trimmed)) out.push_back({Row::Kind::Snippet, i});
}

static void snippetsDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Snippet) return;
    const snippets::Snippet& snippet = g_snippets[row.index];
    view.title = snippet.name;
    view.detail = snippets::preview(snippet.text);
}

static void snippetsActivate(const Row& row, bool alternate) {
    if (row.kind != Row::Kind::Snippet || row.index < 0 || row.index >= (int)g_snippets.size()) return;
    std::wstring currentClipboard;
    auto ctx = snippetContext(currentClipboard);
    auto expanded = snippets::expand(g_snippets[row.index], ctx);
    if (alternate) {  // Ctrl+Enter copies the expanded text, like the clipboard screen
        copyText(expanded.text);
        hide();
        return;
    }
    // shortcut: {cursor} only moves left from the paste end, capped at 200 arrows; wait for the target if it drifts.
    int arrows = expanded.cursorOffsetFromEnd ? (int)(std::min)(*expanded.cursorOffsetFromEnd, (size_t)200) : 0;
    copyForPaste(expanded.text, true);
    pasteInto(g_previous, arrows);
}

static void selectRow(int row) {
    g_sel = row;
    g_scroll = listview::reveal(g_scroll, g_sel, (int)g_rows.size(), kMaxRows);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static void moveSelection(int delta) {
    int n = (int)g_rows.size();
    if (!n) return;
    selectRow(listview::wrap(g_sel, delta, n));
}

static void movePage(int delta) {
    int n = (int)g_rows.size();
    if (!n) return;
    selectRow(listview::pageMove(g_sel, delta, n));
}

static void scrollList(int delta) {
    g_scroll = listview::scrollBy(g_scroll, delta, (int)g_rows.size(), kMaxRows);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static void goBack() {  // back out of a pushed screen, unless its own hotkey opened it or it is the root
    if (g_direct || g_screens.size() <= 1) {
        hide();
        return;
    }
    g_screens.pop_back();
    enterScreen(g_screens.back());
}

// Ctrl+K: the selected row's secondary actions, in a native menu at the row's right edge.
static void actionsMenu() {
    if (g_sel < 0 || g_sel >= (int)g_rows.size()) return;
    const Row& row = g_rows[g_sel];
    actions::Target target;
    target.row = g_sel;
    switch (row.kind) {
    case Row::Kind::App:
        target.kind = actions::Kind::App;
        target.appName = &g_apps[row.index].name;
        target.appId = &g_apps[row.index].id;
        break;
    case Row::Kind::Answer:
        target.kind = actions::Kind::Answer;
        target.answerCopy = &g_answer->copy;
        target.answerGrouped = &g_answer->display;
        break;
    case Row::Kind::Command: target.kind = actions::Kind::ClipboardCommand; break;
    case Row::Kind::Clip: target.kind = actions::Kind::Clip; break;
    case Row::Kind::Snippet: return;
    }
    POINT at{S(kWidth) - S(kPad), S(kBar) + S(kPad) + (g_sel - g_scroll) * S(kRow)};
    ClientToScreen(g_wnd, &at);
    actions::show(g_wnd, at, target, {
        nullptr,
        [](void*, int i, bool alternate) { g_screens.back()->activate(g_rows[i], alternate); },
        [](void*, const std::wstring& text) { copyText(text); },
        [](void*, int i) {
            g_clips.entries.erase(g_clips.entries.begin() + g_rows[i].index);
            g_clipsDirty = true;
            saveClips();  // a deletion is for privacy, so it reaches the disk at once
            refilter();
        },
    });
    if (IsWindowVisible(g_wnd)) SetFocus(g_edit);
}

static LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN) {
        switch (w) {
        case VK_DOWN: moveSelection(1); return 0;
        case VK_UP: moveSelection(-1); return 0;
        case VK_NEXT: movePage(kMaxRows); return 0;
        case VK_PRIOR: movePage(-kMaxRows); return 0;
        case VK_RETURN:
            if (g_sel >= 0 && g_sel < (int)g_rows.size())
                g_screens.back()->activate(g_rows[g_sel], GetKeyState(VK_CONTROL) < 0);
            return 0;
        case VK_ESCAPE: goBack(); return 0;
        case 'K':
            if (GetKeyState(VK_CONTROL) < 0) return actionsMenu(), 0;
            break;
        }
    }
    if (m == WM_MOUSEWHEEL) {
        int delta = GET_WHEEL_DELTA_WPARAM(w);
        if (delta) scrollList(delta > 0 ? -kScrollRows : kScrollRows);
        return 0;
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
    if (g_rows.empty()) return;
    HPEN line = CreatePen(PS_SOLID, 1, kSel);
    HGDIOBJ oldPen = SelectObject(dc, line);
    MoveToEx(dc, 0, S(kBar), nullptr);
    LineTo(dc, rc.right, S(kBar));
    HBRUSH sel = CreateSolidBrush(kSel);
    HPEN selPen = CreatePen(PS_SOLID, 1, kSel);
    SelectObject(dc, g_rowFont);
    SetBkMode(dc, TRANSPARENT);
    HDC iconDc = CreateCompatibleDC(dc);
    RowView view;
    int visible = listview::visibleCount((int)g_rows.size(), kMaxRows);
    for (int i = 0; i < visible && g_scroll + i < (int)g_rows.size(); ++i) {
        int row = g_scroll + i;
        int top = S(kBar) + S(kPad) + i * S(kRow);
        if (row == g_sel) {
            SelectObject(dc, sel);
            SelectObject(dc, selPen);
            RoundRect(dc, S(kPad), top, rc.right - S(kPad), top + S(kRow), S(10), S(10));
        }
        RECT name{S(56), top, rc.right - S(120), top + S(kRow)}, kind{rc.right - S(120), top, rc.right - S(20), top + S(kRow)};
        g_screens.back()->describe(g_rows[row], view);
        if (view.lead) {
            SetTextColor(dc, kSub);
            RECT equals{S(20), top, S(56), top + S(kRow)};
            DrawTextW(dc, view.lead, -1, &equals, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        } else if (view.icon) {
            BITMAP bm;
            GetObjectW(view.icon, sizeof bm, &bm);
            HGDIOBJ old = SelectObject(iconDc, view.icon);
            BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            AlphaBlend(dc, S(20), top + (S(kRow) - S(kIcon)) / 2, S(kIcon), S(kIcon), iconDc, 0, 0, bm.bmWidth,
                       bm.bmHeight, blend);
            SelectObject(iconDc, old);
        }
        SetTextColor(dc, kText);
        DrawTextW(dc, view.title.c_str(), -1, &name, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SetTextColor(dc, kSub);
        DrawTextW(dc, view.detail.c_str(), -1, &kind, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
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
    static HICON icon;
    if (!icon) LoadIconMetric(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), LIM_SMALL, &icon);
    nid.hIcon = icon;
    std::wstring tip = g_hotkey.empty() ? L"Tinycast (no hotkey: click to open)" : L"Tinycast (" + g_hotkey + L")";
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(action, &nid);
}

constexpr int kLauncherHotkey = 1, kClipboardHotkey = 2, kFirstBindingHotkey = 100;  // WM_HOTKEY ids
static std::vector<std::wstring> g_bindingTargets;  // [Hotkeys] targets; hotkey id = kFirstBindingHotkey + index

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

// A whole section as GetPrivateProfileSectionW gives it: NUL-separated "key=value" lines.
static std::wstring settingSection(const wchar_t* name) {
    if (g_settingsPath.empty()) return L"";
    for (DWORD size = 1024;; size *= 2) {
        std::wstring text(size, L'\0');
        DWORD n = GetPrivateProfileSectionW(name, text.data(), size, g_settingsPath.c_str());
        if (n < size - 2 || size >= 1u << 20) return text.resize(n), text;  // size - 2 means it was cut short
    }
}

static std::vector<std::wstring> commandIds() {
    std::vector<std::wstring> ids;
    for (const Command& c : kCommands)
        if (c.enabled()) ids.push_back(c.id);
    return ids;
}

// [Hotkeys]: one global hotkey per app or command. Problems join applySettings' single warning.
static void applyBindings(std::wstring& problem) {
    for (int i = 0; i < (int)g_bindingTargets.size(); ++i) UnregisterHotKey(g_wnd, kFirstBindingHotkey + i);
    g_bindingTargets.clear();
    auto add = [&](const std::wstring& line) {
        if (!problem.empty() && problem.back() != L'\n') problem += L'\n';
        problem += line;
    };
    auto parsed = bindings::parseSection(settingSection(L"Hotkeys"));
    for (auto& line : parsed.invalid) add(L"[Hotkeys] line \"" + line + L"\" is not one Tinycast can read.\n");
    auto commands = commandIds();
    for (auto& b : parsed.bindings) {
        int id = kFirstBindingHotkey + (int)g_bindingTargets.size();
        if (RegisterHotKey(g_wnd, id, b.key.mods | MOD_NOREPEAT, b.key.vk)) g_bindingTargets.push_back(b.target);
        else add(hotkeyProblem(b.hotkeyText.c_str()));
        // The app index fills in on a background thread, so before it has, nothing can be said to be missing.
        if (!g_apps.empty() && bindings::resolve(b.target, g_apps, commands).kind == bindings::Resolved::Kind::None)
            add(L"The hotkey \"" + b.hotkeyText + L"\" is for \"" + b.target + L"\", which matches no app or command.\n");
    }
}

// Resolved when pressed, not when read, because the app index refreshes in the background.
static void fireBinding(int index) {
    if (index < 0 || index >= (int)g_bindingTargets.size()) return;
    auto target = bindings::resolve(g_bindingTargets[index], g_apps, commandIds());
    if (target.kind == bindings::Resolved::Kind::App) {
        const App& app = g_apps[target.app];
        ShellExecuteW(nullptr, nullptr, (L"shell:AppsFolder\\" + app.id).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ranking::visit(g_visits, app.id, L"", now());  // no query typed, so no search term to learn
        if (!g_rankingPath.empty()) ranking::save(g_visits, g_rankingPath);
        hide();
    } else if (target.kind == bindings::Resolved::Kind::Command) {
        for (const Command& c : kCommands)
            if (c.id == target.command && !c.screen) runCommand(c);
            else if (c.id == target.command)
                IsWindowVisible(g_wnd) && !g_screens.empty() && g_screens.back() == c.screen ? hide() : show(c.screen, true);
    }
}

static bool processElevated(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return true;  // cannot inspect it, so treat it as above us
    HANDLE token = nullptr;
    bool elevated = true;
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION info{};
        DWORD size = 0;
        elevated = !GetTokenInformation(token, TokenElevation, &info, sizeof info, &size) || info.TokenIsElevated != 0;
        CloseHandle(token);
    }
    CloseHandle(process);
    return elevated;
}

// Never record keys in Tinycast itself, an elevated app, or a password field.
static bool foregroundBlocked(HWND& foreground, HWND& focus, DWORD& threadId) {
    foreground = GetForegroundWindow();
    focus = nullptr;
    threadId = 0;
    if (!foreground) return true;
    DWORD pid = 0;
    threadId = GetWindowThreadProcessId(foreground, &pid);
    if (pid == GetCurrentProcessId()) return true;
    static DWORD cachedPid = 0;
    static bool cachedElevated = false;
    if (pid != cachedPid) {
        cachedPid = pid;
        static int selfElevated = -1;
        if (selfElevated < 0) selfElevated = processElevated(GetCurrentProcessId()) ? 1 : 0;
        cachedElevated = !selfElevated && processElevated(pid);
    }
    if (cachedElevated) return true;
    GUITHREADINFO gti{sizeof gti};
    focus = threadId && GetGUIThreadInfo(threadId, &gti) && gti.hwndFocus ? gti.hwndFocus : foreground;
    return (GetWindowLongPtrW(focus, GWL_STYLE) & ES_PASSWORD) != 0 ||
           (GetWindowLongPtrW(foreground, GWL_STYLE) & ES_PASSWORD) != 0;
}

static LRESULT CALLBACK snippetKeyProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN)) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
        if (!(k->flags & LLKHF_INJECTED)) {
            if (g_snippetPending >= 0 && g_wnd) {  // any real key cancels a match still waiting to expand
                KillTimer(g_wnd, kSnippetTimer);
                g_snippetPending = -1;
            }
            HWND foreground = nullptr, focus = nullptr;
            DWORD threadId = 0;
            bool blocked = foregroundBlocked(foreground, focus, threadId);
            if (foreground != g_snippetLastForeground || focus != g_snippetLastFocus) {
                g_snippetKeywords.reset();
                g_snippetLastForeground = foreground;
                g_snippetLastFocus = focus;
            }
            if (blocked) {
                g_snippetKeywords.reset();
            } else {
                UINT vk = k->vkCode;
                bool shortcut = (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000) ||
                                (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000) ||
                                vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_MENU ||
                                vk == VK_LMENU || vk == VK_RMENU || vk == VK_LWIN || vk == VK_RWIN;
                std::optional<snippets::KeywordMatcher::Match> match;
                if (shortcut) g_snippetKeywords.process(snippets::KeywordMatcher::resetInput(), now());
                else if (snippets::isModifierKey(vk)) {
                } else if (vk == VK_BACK) {
                    g_snippetKeywords.process(snippets::KeywordMatcher::deleteInput(), now());
                } else if (snippets::isKeywordResetKey(vk)) {
                    g_snippetKeywords.process(snippets::KeywordMatcher::resetInput(), now());
                } else {
                    BYTE state[256]{};
                    GetKeyboardState(state);
                    wchar_t buf[8];
                    HKL layout = GetKeyboardLayout(threadId);
                    int n = ToUnicodeEx(vk, k->scanCode, state, buf, 8, 0, layout);
                    if (n > 0) {
                        std::wstring text;
                        for (int i = 0; i < n; ++i)
                            if (buf[i] >= 0x20 && buf[i] != 0x7F) text += buf[i];
                        if (!text.empty())
                            match = g_snippetKeywords.process(snippets::KeywordMatcher::textInput(text), now());
                    } else if (n < 0) {
                        g_snippetKeywords.process(snippets::KeywordMatcher::resetInput(), now());  // dead key
                    }
                }
                if (match && g_wnd) {
                    g_snippetPending = match->snippet;
                    g_snippetPendingDelete = match->deletionCount;
                    g_snippetTarget = foreground;
                    SetTimer(g_wnd, kSnippetTimer, 30, nullptr);  // let the triggering key reach the app first
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static LRESULT CALLBACK snippetMouseProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN)) {
        const MSLLHOOKSTRUCT* m = (const MSLLHOOKSTRUCT*)l;
        if (!(m->flags & LLMHF_INJECTED)) {
            g_snippetKeywords.reset();  // a click relocates the caret
            if (g_snippetPending >= 0 && g_wnd) {
                KillTimer(g_wnd, kSnippetTimer);
                g_snippetPending = -1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static void applySnippetKeywords(bool enabled) {
    if (enabled && !g_snippetKeyHook && g_wnd) {
        g_snippetKeyHook = SetWindowsHookExW(WH_KEYBOARD_LL, snippetKeyProc, GetModuleHandleW(nullptr), 0);
        if (g_snippetKeyHook) {
            g_snippetMouseHook = SetWindowsHookExW(WH_MOUSE_LL, snippetMouseProc, GetModuleHandleW(nullptr), 0);
            if (!g_snippetMouseHook) {
                UnhookWindowsHookEx(g_snippetKeyHook);
                g_snippetKeyHook = nullptr;
            }
        }
    }
    if (!enabled || !g_snippetKeyHook) {
        if (g_snippetKeyHook) UnhookWindowsHookEx(g_snippetKeyHook);
        if (g_snippetMouseHook) UnhookWindowsHookEx(g_snippetMouseHook);
        g_snippetKeyHook = g_snippetMouseHook = nullptr;
        g_snippetKeywords.reset();
        g_snippetLastForeground = g_snippetLastFocus = nullptr;
    }
}

// Reads settings.ini again: the hotkeys, with Alt+Space or else Ctrl+Alt+Space when none is set, the clipboard and snippets.
static void applySettings() {
    static bool listening;
    g_aliases = userlists::parseAliases(settingSection(L"Aliases"));
    g_favorites = userlists::parseFavorites(settingSection(L"Favorites"));
    g_clipsOn = _wcsicmp(setting(L"clipboardHistory").c_str(), L"off") != 0;  // on unless switched off
    if (g_clipsOn != listening)
        listening = g_clipsOn ? AddClipboardFormatListener(g_wnd) : !RemoveClipboardFormatListener(g_wnd);

    std::wstring keywordSetting = setting(L"snippetKeywords");
    bool keywordsOn = _wcsicmp(keywordSetting.c_str(), L"1") == 0 || _wcsicmp(keywordSetting.c_str(), L"on") == 0 ||
                      _wcsicmp(keywordSetting.c_str(), L"true") == 0;
    applySnippetKeywords(keywordsOn);
    g_snippetsDirty = true;
    if (keywordsOn && g_snippetKeyHook) {
        loadSnippets();  // the hook matches keywords while no screen is open
    } else {
        std::vector<snippets::Snippet>().swap(g_snippets);
        std::vector<snippets::KeywordMatcher::Keyword>().swap(g_snippetKeywords.keywords);
    }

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
    applyBindings(problem);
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
        if (w >= (WPARAM)kFirstBindingHotkey) return fireBinding((int)w - kFirstBindingHotkey), 0;
        const Screen* screen = w == kClipboardHotkey ? &kClipboardScreen : &kAppsScreen;
        bool direct = w == kClipboardHotkey;
        IsWindowVisible(h) && !g_screens.empty() && g_screens.back() == screen ? hide() : show(screen, direct);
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
        if (w == kClipRestoreTimer) finishClipboardRestore();
        if (w == kSnippetTimer) {
            KillTimer(h, kSnippetTimer);
            int index = g_snippetPending;
            size_t deletes = g_snippetPendingDelete;
            HWND target = g_snippetTarget;
            g_snippetPending = -1;
            HWND foreground = nullptr, focus = nullptr;
            DWORD threadId = 0;
            if (index >= 0 && index < (int)g_snippets.size() && IsWindow(target) &&
                !foregroundBlocked(foreground, focus, threadId) && foreground == target) {
                std::wstring currentClipboard;
                auto ctx = snippetContext(currentClipboard);
                auto expanded = snippets::expand(g_snippets[index], ctx);
                int arrows =
                    expanded.cursorOffsetFromEnd ? (int)(std::min)(*expanded.cursorOffsetFromEnd, (size_t)200) : 0;
                copyForPaste(expanded.text, true);
                pasteInto(target, arrows, (int)(std::min)(deletes, (size_t)256));
            }
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) hide();
        return 0;
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE && !g_switchingScreen) refilter();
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
        if (l == WM_LBUTTONUP) show(&kAppsScreen, false);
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
        int row = listview::hitRow(y, S(kRow), g_scroll, (int)g_rows.size(), kMaxRows);
        if (row >= 0 && !g_screens.empty()) g_screens.back()->activate(g_rows[row], false);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(w);
        if (delta) scrollList(delta > 0 ? -kScrollRows : kScrollRows);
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
        if (w) {
            finishClipboardRestore();
            saveClips();
        }
        return 0;
    case WM_DESTROY:
        if (g_snippetKeyHook) UnhookWindowsHookEx(g_snippetKeyHook);
        if (g_snippetMouseHook) UnhookWindowsHookEx(g_snippetMouseHook);
        finishClipboardRestore();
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
        g_snippetsPath = dir + L"\\snippets.ini";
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
                  "; clipboardHistory=off\n"
                  "; Snippets live in snippets.ini beside this file: [Name], an optional keyword= line, a ---\n"
                  "; line, the text to paste, and a line of === to end it. Placeholders include {clipboard},\n"
                  "; {date}, {time}, {datetime}, {day}, {uuid}, {cursor}, and format= / offset= options.\n"
                  "; 1 turns on expanding snippet keywords while typing in other apps (off by default).\n"
                  "; snippetKeywords=1\n"
                  "\n"
                  "; A global hotkey for any app or command, one per line: hotkey=app name, app ID or command ID.\n"
                  "[Hotkeys]\n"
                  "; Ctrl+Alt+T=Windows Terminal\n"
                  "; Ctrl+Alt+C=tinycast:clipboard\n"
                  "\n"
                  "; Short names for an app or command: alias=app name or app ID.\n"
                  "[Aliases]\n"
                  "; vs=Visual Studio Code\n"
                  "\n"
                  "; Apps listed when the search is empty, in this order.\n"
                  "[Favorites]\n"
                  "; 1=Visual Studio Code\n"
                  "; 2=Calculator\n",
                  f);
            fclose(f);
        }
        if (FILE* f; !_wfopen_s(&f, g_snippetsPath.c_str(), L"wx")) {
            fputs("; Tinycast snippets. Each snippet starts with its name in [brackets], an optional\n"
                  "; keyword= line, then --- on its own line, the text to paste, and === to end it.\n"
                  "; Placeholders: {clipboard}, {date}, {time}, {datetime}, {day}, {uuid}, {cursor},\n"
                  "; and {date format=\"yyyy-MM-dd\"} or {time offset=\"+1h\"}. For example:\n"
                  "; [Signature]\n"
                  "; keyword=!sig\n"
                  "; ---\n"
                  "; Best,\n"
                  "; Sergi\n"
                  "; ===\n",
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
    SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)kAppsScreen.cue);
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
