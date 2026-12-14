#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/layouts.h"

using namespace layouts;

static Rect at(int l, int t, int r, int b) { return {l, t, r, b}; }

static Entry entry(std::wstring app, std::wstring appId, std::wstring title, std::wstring display, Rect work,
                   NormRect rect = {}, WindowState state = WindowState::Normal) {
    Entry e;
    e.app = std::move(app);
    e.appId = std::move(appId);
    e.title = std::move(title);
    e.display = std::move(display);
    e.work = work;
    e.setRect(rect);
    e.state = state;
    return e;
}

static bool sameRect(const Rect& a, const Rect& b) { return a == b; }

int main() {
    // Normalize/denormalize inside a work area, including negative display coordinates.
    Rect work = at(0, 16, 1920, 1040);
    Rect win = at(480, 272, 1440, 784);
    NormRect n = normalize(win, work);
    assert(std::fabs(n.x0 - 0.25) < 1e-9 && std::fabs(n.y0 - 0.25) < 1e-9);
    assert(std::fabs(n.x1 - 0.75) < 1e-9 && std::fabs(n.y1 - 0.75) < 1e-9);
    assert(sameRect(denormalize(n, work), win));

    Rect leftWork = at(-1920, 0, 0, 1040);
    Rect leftWin = at(-1440, 260, -480, 780);
    NormRect ln = normalize(leftWin, leftWork);
    assert(std::fabs(ln.x0 - 0.25) < 1e-9 && std::fabs(ln.x1 - 0.75) < 1e-9);
    assert(sameRect(denormalize(ln, leftWork), leftWin));

    // A stored fraction follows a resolution change on the same work area.
    Rect bigger = at(0, 0, 3840, 2160);
    assert(sameRect(denormalize(n, bigger), at(960, 540, 2880, 1620)));
    NormRect half = sanitize({0.5, 0, 1, 1});
    assert(sameRect(denormalize(half, bigger), at(1920, 0, 3840, 2160)));

    // Fractions clamp into the box; degenerate frames floor at one pixel.
    NormRect clamped = normalize(at(-500, -100, 2500, 2000), work);
    assert((clamped == NormRect{0, 0, 1, 1}));
    NormRect degenerate = sanitize({2, -1, -2, 5});
    assert((degenerate == NormRect{0, 0, 1, 1}));
    Rect tiny = denormalize({0.5, 0.5, 0.5, 0.5}, work);
    assert(tiny.right - tiny.left >= 1 && tiny.bottom - tiny.top >= 1);
    assert(denormalize({0, 0, 1, 1}, at(0, 0, 0, 0)) == Rect{});

    // Displays: exact device and work, same device at a new resolution, same work on another device,
    // then the nearest display by centre.
    std::vector<Display> displays = {
        {L"\\\\.\\DISPLAY1", at(0, 0, 1920, 1040)},
        {L"\\\\.\\DISPLAY2", at(1920, 0, 3840, 1040)},
    };
    Entry e = entry(L"a.exe", L"", L"", L"\\\\.\\DISPLAY2", at(1920, 0, 3840, 1040));
    assert(matchDisplay(e, displays) == 1);
    e.work = at(1920, 0, 2560, 1400);  // same device, resolution changed
    assert(matchDisplay(e, displays) == 1);
    e.display = L"\\\\.\\DISPLAY9";
    e.work = at(0, 0, 1920, 1040);  // same work area, renamed device
    assert(matchDisplay(e, displays) == 0);
    e.work = at(1600, 0, 3520, 1040);  // missing display, overlapping and nearer DISPLAY2
    assert(matchDisplay(e, displays) == 1);
    e.work = at(-2000, 0, -80, 1040);
    assert(matchDisplay(e, displays) == 0);
    assert(matchDisplay(e, {}) == -1);
    e.display = L"\\\\.\\display2";  // device names are case-blind
    e.work = at(1920, 0, 3840, 1040);
    assert(matchDisplay(e, displays) == 1);

    // Window to display: largest overlap, then centre, then nearest.
    assert(displayForRect(at(1800, 100, 2200, 500), displays) == 1);
    assert(displayForRect(at(1900, 100, 2100, 500), displays) == 1);
    assert(displayForRect(at(5000, 5000, 5200, 5200), displays) == 1);
    assert(displayForRect(at(-500, 0, 100, 100), displays) == 0);
    assert(displayForRect(win, {}) == -1);

    // Title similarity follows RoomWindowMatcher: folded, meaningful shared text.
    assert(similarTitle(L"Report \u2014 draft 3", L"Report \u2014 draft 4"));
    assert(similarTitle(L"Quarterly report final", L"quarterly report"));
    assert(similarTitle(L"Caf\u00e9 report", L"cafe report"));
    assert(!similarTitle(L"abc", L"abc"));
    assert(!similarTitle(L"Notes", L"Terminal"));
    assert(!similarTitle(L"abcdefghijk111111111", L"abcdefghijk222222222"));  // common 11 < 12

    // Matching: still same app identity only; exact title wins across entries, then similar, then free.
    std::vector<Entry> entries = {
        entry(L"C:\\Apps\\Notes.exe", L"notes!App", L"Report \u2014 draft 4", L"\\\\.\\DISPLAY1", work),
        entry(L"C:\\Apps\\Notes.exe", L"notes!App", L"Report \u2014 draft 3", L"\\\\.\\DISPLAY1", work),
        entry(L"C:\\Apps\\Code.exe", L"", L"main.cpp - Code", L"\\\\.\\DISPLAY1", work),
    };
    std::vector<LiveWindow> live = {
        {11, L"D:\\Other\\notes.exe", L"NOTES!APP", L"Report \u2014 draft 3"},  // same AppUserModelID
        {12, L"C:\\Apps\\Notes.exe", L"different", L"Report \u2014 draft 4"},
        {13, L"C:\\Apps\\Notes.exe", L"", L"Untitled"},
        {14, L"c:\\apps\\code.exe", L"", L"main.cpp - Code"},
    };
    auto matched = matchAll(entries, live);
    assert((matched == std::vector<int>{1, 0, 3}));
    auto pre = matchAll(entries, live, {true, true, false, false});
    assert(pre[0] == 2 && pre[1] == -1 && pre[2] == 3);  // exact title window claimed; falls to free window

    std::vector<Entry> one = {entries[2]};
    std::vector<LiveWindow> noApp = {{1, L"C:\\Other.exe", L"", L"main.cpp - Code"}};
    assert(matchAll(one, noApp)[0] == -1);  // never crosses app identity
    std::vector<LiveWindow> untitled = {{1, L"c:\\apps\\code.exe", L"", L"Untitled"}};
    assert(matchAll(one, untitled)[0] == 0);  // last pass takes any window of the app
    assert(findWindow(entries[0], live) == 1);
    std::vector<bool> used = {true, true, false, false};
    assert(findWindow(entries[0], live, used) == 2);
    assert(findWindow(entries[2], live, {false, false, false, true}) == -1);

    // Plan: every entry resolves on the mapped display, existing windows bind, missing ones launch.
    Layout layout;
    layout.name = L"Office";
    layout.entries = {
        entry(L"C:\\Apps\\Notes.exe", L"notes!App", L"Report \u2014 draft 4", L"\\\\.\\DISPLAY9",
              at(1920, 0, 3840, 1040), {0.5, 0, 1, 1}, WindowState::Maximized),
        entry(L"C:\\Apps\\Code.exe", L"", L"main.cpp - Code", L"\\\\.\\DISPLAY1", at(0, 0, 1920, 1040),
              {0, 0, 0.5, 1}, WindowState::Minimized),
    };
    std::vector<LiveWindow> planLive = {
        {21, L"C:\\Apps\\Notes.exe", L"notes!App", L"Other"},
        {22, L"C:\\Apps\\Code.exe", L"", L"main.cpp - Code"},
    };
    auto items = plan(layout, displays, planLive);
    assert(items.size() == 2);
    assert(items[0].entry == 0 && items[0].display == 1 && items[0].live == 0);
    assert(items[0].target == at(2880, 0, 3840, 1040));  // right half of DISPLAY2's work area
    assert(items[0].state == WindowState::Maximized);
    assert(items[1].entry == 1 && items[1].display == 0 && items[1].live == 1);
    assert(items[1].target == at(0, 0, 960, 1040));
    assert(items[1].state == WindowState::Minimized);
    std::vector<LiveWindow> onlyOne = {planLive[1]};
    auto launchItems = plan(layout, displays, onlyOne);
    assert(launchItems.size() == 2 && launchItems[0].live == -1 && launchItems[1].live == 0);
    assert(plan(layout, {}, planLive).empty());

    // layouts.ini write/parse round trip.
    Layout office;
    office.name = L"Office";
    office.entries = {
        entry(L"C:\\Program Files\\Code=1\\Code.exe", L"Pkg!App", L"main.cpp - Code", L"\\\\.\\DISPLAY1",
              at(0, 0, 1920, 1040), {0, 0, 0.5, 1}, WindowState::Normal),
        entry(L"", L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App", L"PowerShell", L"\\\\.\\DISPLAY2",
              at(1920, 0, 3840, 1040), {0.25, 0.25, 0.75, 0.75}, WindowState::Maximized),
    };
    Layout home;
    home.name = L"Home";
    home.entries = {entry(L"C:\\Apps\\Music.exe", L"", L"", L"\\\\.\\DISPLAY1", at(0, 40, 1920, 1040),
                          {0.5, 0.5, 1, 1}, WindowState::Minimized)};
    std::vector<Layout> source = {home, office};  // parse sorts by name
    std::wstring text = write(source);
    auto parsed = parse(text);
    assert(parsed.size() == 2);
    assert(parsed[0].name == L"Home" && parsed[1].name == L"Office");
    assert(parsed[0].entries[0].state == WindowState::Minimized);
    assert(parsed[0].entries[0].title.empty());
    assert(parsed[1].entries.size() == 2);
    assert(parsed[1].entries[0].app == L"C:\\Program Files\\Code=1\\Code.exe");
    assert(parsed[1].entries[0].appId == L"Pkg!App");
    assert(parsed[1].entries[0].title == L"main.cpp - Code");
    assert(parsed[1].entries[0].work == at(0, 0, 1920, 1040));
    assert(parsed[1].entries[0].rect() == (NormRect{0, 0, 0.5, 1}));
    assert(parsed[1].entries[1].app.empty());
    assert(parsed[1].entries[1].appId == L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");
    assert(parsed[1].entries[1].state == WindowState::Maximized);
    assert(parsed[1].entries[1].rect() == (NormRect{0.25, 0.25, 0.75, 0.75}));
    assert(write(parsed) == text);

    // Hand-written ini: comments, CRLF, BOM, missing state, bad entries dropped, clamping, duplicates.
    const wchar_t raw[] = L"\uFEFF; comment\r\n"
                          L"  [ Zeta ]  \r\n"
                          L"2.app=C:\\B.exe\r\n"
                          L"2.work=0,0,1000,1000\r\n"
                          L"2.rect=-1,0.2,2,0.8\r\n"
                          L"2.state=maximized\r\n"
                          L"2.title=Second\r\n"
                          L"1.appId=Some!App\r\n"
                          L"1.display=\\\\.\\DISPLAY1\r\n"
                          L"1.work=0,0,1000,1000\r\n"
                          L"1.rect=0.1,0.1,0.9,0.9\r\n"
                          L"bad line without equals\r\n"
                          L"3.app=C:\\Bad.exe\r\n"          // no work area: dropped
                          L"4.work=0,0,1000,1000\r\n"       // no app: dropped
                          L"99.app=C:\\Out.exe\r\n"
                          L"\r\n"
                          L"[alpha]\r\n"
                          L"1.app=C:\\A.exe\r\n"
                          L"1.work=0,0,1000,1000\r\n"
                          L"\r\n"
                          L"[ALPHA]\r\n"                   // duplicate name: skipped
                          L"1.app=C:\\Dup.exe\r\n"
                          L"1.work=0,0,1000,1000\r\n"
                          L"[Empty]\r\n"
                          L"[Broken]\r\n"
                          L"1.app=C:\\X.exe\r\n";          // no work: layout dropped, last line no newline
    parsed = parse(raw);
    assert(parsed.size() == 2);
    assert(parsed[0].name == L"alpha" && parsed[0].entries.size() == 1);
    assert(parsed[0].entries[0].app == L"C:\\A.exe");
    assert(parsed[0].entries[0].state == WindowState::Normal);
    assert(parsed[0].entries[0].rect() == (NormRect{0, 0, 1, 1}));
    assert(parsed[1].name == L"Zeta" && parsed[1].entries.size() == 2);
    assert(parsed[1].entries[0].appId == L"Some!App");
    assert(parsed[1].entries[0].title.empty());
    assert(parsed[1].entries[1].app == L"C:\\B.exe" && parsed[1].entries[1].title == L"Second");
    assert(parsed[1].entries[1].state == WindowState::Maximized);
    assert(parsed[1].entries[1].work == at(0, 0, 1000, 1000));
    assert(parsed[1].entries[1].rect() == (NormRect{0, 0.2, 1, 0.8}));
    assert(parse(L"").empty());
    assert(parse(L"; only comments\n[NoEntries]\n").empty());
    assert(write(parse(raw)).find(L"99.") == std::wstring::npos);

    // ids, summaries, lookup and fuzzy search.
    assert(id(L"Office") == L"layout:Office");
    assert(findByName(parsed, L"zeta") == 1);
    assert(findByName(parsed, L"missing") == -1);
    assert(findById(parsed, L"layout:alpha") == 0);
    assert(findById(parsed, L"layout:ZETA") == 1);
    assert(findById(parsed, L"tinycast:clipboard") == -1);
    assert(summary(office) == L"2 windows \u00B7 2 displays");
    assert(summary(home) == L"1 windows");
    auto found = search(parsed, L"");
    assert((found == std::vector<int>{0, 1}));
    found = search(parsed, L"zet");
    assert(found.size() == 1 && found[0] == 1);
    found = search(parsed, L"zzz");
    assert(found.empty());

    // States parse case-blind and unknown reads as normal.
    assert(parseState(L"MAXIMIZED") == WindowState::Maximized);
    assert(parseState(L"minimized") == WindowState::Minimized);
    assert(parseState(L"bogus") == WindowState::Normal);
    assert(std::wstring(stateName(WindowState::Normal)) == L"normal");

    // Launch target: packaged AppsFolder, classic exe path, then AppsFolder fallback.
    Entry packaged = entry(L"C:\\Windows\\SystemApps\\Terminal.exe", L"Pkg!App", L"", L"", work);
    assert(launchTarget(packaged) == L"shell:AppsFolder\\Pkg!App");
    Entry classic = entry(L"C:\\Apps\\Code.exe", L"SomeAppId", L"", L"", work);
    assert(launchTarget(classic) == L"C:\\Apps\\Code.exe");
    Entry idOnly = entry(L"", L"SomeAppId", L"", L"", work);
    assert(launchTarget(idOnly) == L"shell:AppsFolder\\SomeAppId");
    assert(launchTarget(Entry{}).empty());

    std::puts("layouts_test: all passed");
}
