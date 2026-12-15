#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/menusearch.h"
#include "../src/menuautomation.h"

using namespace menusearch;

static UINT g_command = 0, g_commandNotify = 0xFFFF, g_system = 0;
static int g_commands = 0, g_systems = 0;

static LRESULT CALLBACK menuTestProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND) {
        g_command = LOWORD(w);
        g_commandNotify = HIWORD(w);
        ++g_commands;
        return 0;
    }
    if (m == WM_SYSCOMMAND) {
        g_system = (UINT)w;
        ++g_systems;
        return 0;  // don't let SC_CLOSE destroy the window
    }
    return DefWindowProcW(h, m, w, l);
}

static void pumpMessages() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static Node leaf(std::wstring title, std::wstring shortcut = {}, bool enabled = true, bool hidden = false,
                 bool separator = false, bool canPress = true) {
    Node n;
    n.title = std::move(title);
    n.shortcut = std::move(shortcut);
    n.enabled = enabled;
    n.hidden = hidden;
    n.separator = separator;
    n.canPress = canPress;
    return n;
}

static Node submenu(std::wstring title, std::vector<Node> children) {
    Node n;
    n.title = std::move(title);
    n.hasSubmenu = true;
    n.children = std::move(children);
    return n;
}

int main() {
    // Win32 menu labels: access-key ampersands stripped, && is a literal &, shortcut after the first tab.
    auto l = parseLabel(L"&Save\tCtrl+S");
    assert(l.title == L"Save" && l.shortcut == L"Ctrl+S");
    l = parseLabel(L"Save &As...");
    assert(l.title == L"Save As..." && l.shortcut.empty());
    l = parseLabel(L"A && B");
    assert(l.title == L"A & B" && l.shortcut.empty());
    l = parseLabel(L"  &Open  \t  Ctrl+O  ");
    assert(l.title == L"Open" && l.shortcut == L"Ctrl+O");
    l = parseLabel(L"\tCtrl+Q");
    assert(l.title.empty() && l.shortcut == L"Ctrl+Q");
    l = parseLabel(L"&Export");
    assert(l.title == L"Export");

    // Paths, ids and menu components use upstream's separators.
    auto pdf = makeItem(L"PDF", {L"File", L"Export"}, L"Ctrl+S");
    assert(pdf.path == L"File > Export > PDF");
    assert(pdf.menu() == L"File");
    assert(pdf.menuPath() == L"File > Export");
    assert(pdf.submenuPath() == L"Export");
    assert(pdf.id() == std::wstring(L"File") + L'\x1f' + L"Export" + L'\x1f' + L"PDF");
    assert(pdf.shortcut == L"Ctrl+S");
    auto top = makeItem(L"Only");
    assert(top.menu().empty() && top.menuPath().empty() && top.submenuPath().empty());
    assert(top.id() == L"Only" && top.path == L"Only");

    // Eligibility requires enabled, visible, not a separator, pressable and non-blank.
    assert(isEligible(L"Open", true, false, false, true));
    assert(!isEligible(L"Open", false, false, false, true));
    assert(!isEligible(L"Open", true, true, false, true));
    assert(!isEligible(L"Open", true, false, true, true));
    assert(!isEligible(L"Open", true, false, false, false));
    assert(!isEligible(L"   ", true, false, false, true));

    // Collect refuses separators, disabled, hidden, empty and unpressable leaves; keeps path order.
    std::vector<Node> tree{
        submenu(L"File",
                {
                    leaf(L"New", L"Ctrl+N"),
                    leaf(L"---", {}, true, false, true),
                    leaf(L"Disabled", {}, false),
                    leaf(L"Hidden", {}, true, true),
                    leaf(L"NoPress", {}, true, false, false, false),
                    leaf(L"   "),
                    submenu(L"Export", {leaf(L"PDF", L"Ctrl+S"), leaf(L"PNG")}),
                }),
        leaf(L"RootLeaf"),
    };
    auto items = collect(tree);
    assert(items.size() == 4);
    assert(items[0].path == L"File > New" && items[0].shortcut == L"Ctrl+N");
    assert(items[1].path == L"File > Export > PDF" && items[1].shortcut == L"Ctrl+S");
    assert(items[2].path == L"File > Export > PNG");
    assert(items[3].path == L"RootLeaf");

    // Metadata on nodes rides through to the item.
    Node cmd = leaf(L"Run", L"F5");
    cmd.commandId = 42;
    cmd.systemMenu = true;
    cmd.uia = true;
    auto meta = collect({submenu(L"M", {cmd})});
    assert(meta.size() == 1 && meta[0].commandId == 42 && meta[0].systemMenu && meta[0].uia);

    // A submenu with hasSubmenu but no children (collapsed or lazy) yields no leaf of its own.
    Node emptySub;
    emptySub.title = L"Lazy";
    emptySub.hasSubmenu = true;
    assert(collect({emptySub}).empty());
    assert(collect({submenu(L"", {leaf(L"NamelessParentChild")})})[0].path == L"NamelessParentChild");

    // Exact duplicate paths are emitted once.
    auto dup = collect({submenu(L"File", {leaf(L"Save"), leaf(L"Save")}), submenu(L"File", {leaf(L"Save")})});
    assert(dup.size() == 1 && dup[0].path == L"File > Save");

    // Each submenu contributes at most perSubmenuLimit leaves; the bar level is not capped.
    std::vector<Node> manySub;
    for (int i = 0; i < 250; ++i) manySub.push_back(leaf(L"Item" + std::to_wstring(i)));
    auto capped = collect({submenu(L"Big", manySub)});
    assert(capped.size() == kPerSubmenuLimit);
    std::vector<Node> manyRoot;
    for (int i = 0; i < 250; ++i) manyRoot.push_back(leaf(L"Root" + std::to_wstring(i)));
    assert(collect(manyRoot).size() == 250);

    // Depth is bounded at kMaxDepth.
    Node deep = leaf(L"Bottom");
    for (int i = 0; i < kMaxDepth + 2; ++i) deep = submenu(L"Level" + std::to_wstring(i), {deep});
    assert(collect({deep}).empty());

    // The whole snapshot is bounded, and cancellation stops early.
    std::vector<Node> huge;
    for (int i = 0; i < 2500; ++i) huge.push_back(leaf(L"Huge" + std::to_wstring(i)));
    assert(collect(huge).size() == kItemLimit);
    int calls = 0;
    auto cancelSoon = [&] { return ++calls > 5; };
    assert(collect(huge, cancelSoon).size() <= 5);

    // Ranking: empty query returns no rows (the screen lists the snapshot itself).
    std::vector<Item> menu{
        makeItem(L"New", {L"File"}, L"Ctrl+N"),
        makeItem(L"PDF", {L"File", L"Export"}, L"Ctrl+S"),
        makeItem(L"Find", {L"Edit"}, L"Ctrl+F"),
        makeItem(L"Copy", {L"Edit"}, L"Ctrl+C"),
        makeItem(L"Copy", {L"File"}),
        makeItem(L"Save As...", {L"File"}),
    };
    assert(rank(menu, match::SearchText{}).empty());

    // Fuzzy title and path hits, with an exact title leading.
    auto query = match::text(L"pdf");
    auto found = rank(menu, query);
    assert(found.size() == 1 && found[0] == 1);
    query = match::text(L"export pdf");
    found = rank(menu, query);
    assert(!found.empty() && found[0] == 1);
    query = match::text(L"new");
    found = rank(menu, query);
    assert(!found.empty() && found[0] == 0);
    query = match::text(L"save as");
    found = rank(menu, query);
    assert(!found.empty() && found[0] == 5);
    // Equal hits break ties by path, then title, case-insensitively.
    query = match::text(L"copy");
    found = rank(menu, query);
    assert(found.size() == 2 && found[0] == 3 && found[1] == 4);
    assert(rank(menu, match::text(L"zzzz")).empty());

    // Whitespace terms fall back to matching every term against the title.
    std::vector<Item> words{makeItem(L"Save as PDF", {L"File"}), makeItem(L"Save", {L"File"})};
    found = rank(words, match::text(L"save pdf"));
    assert(found.size() == 1 && found[0] == 0);

    // Ranking is capped at upstream's result limit.
    std::vector<Item> many(250, makeItem(L"Window", {L"View"}));
    assert(rank(many, match::text(L"window")).size() == kResultLimit);

    // Classic Win32 walker against a window and menu this test creates itself.
    WNDCLASSW wc{};
    wc.lpfnWndProc = menuTestProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NanoCastMenuSearchTest";
    assert(RegisterClassW(&wc));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Menu test", WS_OVERLAPPEDWINDOW, 0, 0, 200, 160, nullptr,
                                nullptr, wc.hInstance, nullptr);
    assert(hwnd);

    bool hasBar = false;
    assert(walkWin32(hwnd, &hasBar).empty() && !hasBar);  // no application menu yet

    HMENU exportMenu = CreatePopupMenu();
    HMENU fileMenu = CreatePopupMenu();
    HMENU bar = CreateMenu();
    assert(exportMenu && fileMenu && bar);
    AppendMenuW(exportMenu, MF_STRING, 102, L"&PDF\tCtrl+S");
    AppendMenuW(exportMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(exportMenu, MF_STRING | MF_GRAYED, 104, L"Disabled");
    AppendMenuW(fileMenu, MF_STRING, 101, L"&New\tCtrl+N");
    AppendMenuW(fileMenu, MF_POPUP, (UINT_PTR)exportMenu, L"&Export");
    AppendMenuW(fileMenu, MF_STRING, 103, L"Save &As");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)fileMenu, L"&File");
    assert(SetMenu(hwnd, bar));

    hasBar = false;
    auto walked = walkWin32(hwnd, &hasBar);
    assert(hasBar);
    auto byPath = [&](const std::wstring& path) -> const Item* {
        for (const auto& item : walked)
            if (item.path == path) return &item;
        return nullptr;
    };
    const Item* newItem = byPath(L"File > New");
    assert(newItem && newItem->shortcut == L"Ctrl+N" && newItem->commandId == 101 && !newItem->systemMenu &&
           !newItem->uia);
    const Item* pdfItem = byPath(L"File > Export > PDF");
    assert(pdfItem && pdfItem->shortcut == L"Ctrl+S" && pdfItem->commandId == 102 &&
           pdfItem->menu() == L"File" && pdfItem->submenuPath() == L"Export");
    const Item* saveItem = byPath(L"File > Save As");
    assert(saveItem && saveItem->shortcut.empty() && saveItem->commandId == 103);
    assert(!byPath(L"File > Export > Disabled"));  // disabled leaves are not eligible, as upstream
    for (const auto& item : walked)
        assert(item.title.find(L'\t') == std::wstring::npos && item.title.find(L'&') == std::wstring::npos);

    // Posting WM_COMMAND reaches the window with the menu item id.
    assert(invokeWin32(hwnd, *pdfItem));
    pumpMessages();
    assert(g_commands == 1 && g_command == 102 && g_commandNotify == 0);

    // The system menu rides along as "System" and posts WM_SYSCOMMAND.
    const Item* closeItem = nullptr;
    for (const auto& item : walked)
        if (item.systemMenu && item.commandId == SC_CLOSE) closeItem = &item;
    assert(closeItem && closeItem->path.starts_with(L"System > "));
    assert(invokeWin32(hwnd, *closeItem));
    pumpMessages();
    assert(g_systems == 1 && g_system == SC_CLOSE);

    // A UIA item is never posted as a Win32 command.
    Item uiaItem = *pdfItem;
    uiaItem.uia = true;
    assert(!invokeWin32(hwnd, uiaItem));
    pumpMessages();
    assert(g_commands == 1);

    DestroyWindow(hwnd);

    // UIA entry points refuse an invalid window without touching COM.
    std::vector<Item> uiaItems;
    bool uiaBar = true;
    assert(!menuautomation::walkUia(nullptr, uiaItems, &uiaBar) && !uiaBar && uiaItems.empty());
    assert(!menuautomation::invokeUia(nullptr, {}, L"Close"));

    std::puts("menusearch_test: all passed");
}
