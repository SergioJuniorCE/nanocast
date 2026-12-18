package main

import (
	"strconv"
	"testing"
	"time"
)

func menuTestLeaf(title, shortcut string, enabled, hidden, separator, canPress bool) menuNode {
	return menuNode{Title: title, Shortcut: shortcut, Enabled: enabled, Hidden: hidden, Separator: separator, CanPress: canPress}
}

func menuTestSubmenu(title string, children ...menuNode) menuNode {
	return menuNode{Title: title, HasSubmenu: true, Children: children}
}

func TestMenuSearchPure(t *testing.T) {
	// Win32 menu labels: access-key ampersands stripped, && is a literal &, shortcut after first tab.
	l := parseMenuLabel("&Save\tCtrl+S")
	if l.Title != "Save" || l.Shortcut != "Ctrl+S" {
		t.Fatalf("parseLabel = %+v", l)
	}
	l = parseMenuLabel("Save &As...")
	if l.Title != "Save As..." || l.Shortcut != "" {
		t.Fatalf("parseLabel = %+v", l)
	}
	l = parseMenuLabel("A && B")
	if l.Title != "A & B" || l.Shortcut != "" {
		t.Fatalf("parseLabel = %+v", l)
	}
	l = parseMenuLabel("  &Open  \t  Ctrl+O  ")
	if l.Title != "Open" || l.Shortcut != "Ctrl+O" {
		t.Fatalf("parseLabel = %+v", l)
	}
	l = parseMenuLabel("\tCtrl+Q")
	if l.Title != "" || l.Shortcut != "Ctrl+Q" {
		t.Fatalf("parseLabel = %+v", l)
	}
	if l = parseMenuLabel("&Export"); l.Title != "Export" {
		t.Fatalf("parseLabel = %+v", l)
	}

	pdf := makeMenuItem("PDF", []string{"File", "Export"}, "Ctrl+S")
	if pdf.Path != "File > Export > PDF" || pdf.Menu() != "File" || pdf.MenuPath() != "File > Export" ||
		pdf.SubmenuPath() != "Export" || pdf.Shortcut != "Ctrl+S" {
		t.Fatalf("item paths = %+v", pdf)
	}
	if pdf.ID() != "File\x1fExport\x1fPDF" {
		t.Fatalf("id = %q", pdf.ID())
	}
	top := makeMenuItem("Only", nil, "")
	if top.Menu() != "" || top.MenuPath() != "" || top.SubmenuPath() != "" || top.ID() != "Only" || top.Path != "Only" {
		t.Fatalf("top item = %+v", top)
	}

	if !menuIsEligible("Open", true, false, false, true) ||
		menuIsEligible("Open", false, false, false, true) ||
		menuIsEligible("Open", true, true, false, true) ||
		menuIsEligible("Open", true, false, true, true) ||
		menuIsEligible("Open", true, false, false, false) ||
		menuIsEligible("   ", true, false, false, true) {
		t.Fatal("eligibility check failed")
	}

	tree := []menuNode{
		menuTestSubmenu("File",
			menuTestLeaf("New", "Ctrl+N", true, false, false, true),
			menuTestLeaf("---", "", true, false, true, true),
			menuTestLeaf("Disabled", "", false, false, false, true),
			menuTestLeaf("Hidden", "", true, true, false, true),
			menuTestLeaf("NoPress", "", true, false, false, false),
			menuTestLeaf("   ", "", true, false, false, true),
			menuTestSubmenu("Export",
				menuTestLeaf("PDF", "Ctrl+S", true, false, false, true),
				menuTestLeaf("PNG", "", true, false, false, true),
			),
		),
		menuTestLeaf("RootLeaf", "", true, false, false, true),
	}
	items := collectMenuItems(tree)
	if len(items) != 4 {
		t.Fatalf("collected %d items: %+v", len(items), items)
	}
	if items[0].Path != "File > New" || items[0].Shortcut != "Ctrl+N" {
		t.Errorf("item 0 = %+v", items[0])
	}
	if items[1].Path != "File > Export > PDF" || items[1].Shortcut != "Ctrl+S" {
		t.Errorf("item 1 = %+v", items[1])
	}
	if items[2].Path != "File > Export > PNG" || items[3].Path != "RootLeaf" {
		t.Errorf("items 2/3 = %+v %+v", items[2], items[3])
	}

	cmd := menuTestLeaf("Run", "F5", true, false, false, true)
	cmd.CommandID = 42
	cmd.System = true
	cmd.UIA = true
	meta := collectMenuItems([]menuNode{menuTestSubmenu("M", cmd)})
	if len(meta) != 1 || meta[0].CommandID != 42 || !meta[0].System || !meta[0].UIA {
		t.Fatalf("metadata = %+v", meta)
	}

	emptySub := menuNode{Title: "Lazy", HasSubmenu: true}
	if len(collectMenuItems([]menuNode{emptySub})) != 0 {
		t.Error("empty submenu yielded a leaf")
	}
	if got := collectMenuItems([]menuNode{menuTestSubmenu("", menuTestLeaf("NamelessParentChild", "", true, false, false, true))}); len(got) != 1 || got[0].Path != "NamelessParentChild" {
		t.Errorf("nameless parent = %+v", got)
	}

	dup := collectMenuItems([]menuNode{
		menuTestSubmenu("File", menuTestLeaf("Save", "", true, false, false, true), menuTestLeaf("Save", "", true, false, false, true)),
		menuTestSubmenu("File", menuTestLeaf("Save", "", true, false, false, true)),
	})
	if len(dup) != 1 || dup[0].Path != "File > Save" {
		t.Errorf("duplicates = %+v", dup)
	}

	var manySub []menuNode
	for i := 0; i < 250; i++ {
		manySub = append(manySub, menuTestLeaf("Item"+strconv.Itoa(i), "", true, false, false, true))
	}
	if got := collectMenuItems([]menuNode{menuTestSubmenu("Big", manySub...)}); len(got) != menuSearchPerSubmenuLimit {
		t.Errorf("per-submenu cap = %d", len(got))
	}
	var manyRoot []menuNode
	for i := 0; i < 250; i++ {
		manyRoot = append(manyRoot, menuTestLeaf("Root"+strconv.Itoa(i), "", true, false, false, true))
	}
	if got := collectMenuItems(manyRoot); len(got) != 250 {
		t.Errorf("root leaves = %d", len(got))
	}

	deep := menuTestLeaf("Bottom", "", true, false, false, true)
	for i := 0; i < menuSearchMaxDepth+2; i++ {
		deep = menuTestSubmenu("Level"+strconv.Itoa(i), deep)
	}
	if got := collectMenuItems([]menuNode{deep}); len(got) != 0 {
		t.Errorf("deep tree = %d", len(got))
	}

	var huge []menuNode
	for i := 0; i < 2500; i++ {
		huge = append(huge, menuTestLeaf("Huge"+strconv.Itoa(i), "", true, false, false, true))
	}
	if got := collectMenuItems(huge); len(got) != menuSearchItemLimit {
		t.Errorf("item cap = %d", len(got))
	}
	calls := 0
	cancelSoon := func() bool { calls++; return calls > 5 }
	if got := collectMenuItemsCancelled(huge, cancelSoon); len(got) > 5 {
		t.Errorf("cancel = %d", len(got))
	}
}

func TestMenuSearchRank(t *testing.T) {
	menu := []menuItem{
		makeMenuItem("New", []string{"File"}, "Ctrl+N"),
		makeMenuItem("PDF", []string{"File", "Export"}, "Ctrl+S"),
		makeMenuItem("Find", []string{"Edit"}, "Ctrl+F"),
		makeMenuItem("Copy", []string{"Edit"}, "Ctrl+C"),
		makeMenuItem("Copy", []string{"File"}, ""),
		makeMenuItem("Save As...", []string{"File"}, ""),
	}
	if got := rankMenuItems(menu, SearchText{}); len(got) != 0 {
		t.Fatalf("empty query = %v", got)
	}
	check := func(q string, want ...int) {
		t.Helper()
		got := rankMenuItems(menu, Text(q))
		if len(got) != len(want) {
			t.Fatalf("rank(%q) = %v, want %v", q, got, want)
		}
		for i := range want {
			if got[i] != want[i] {
				t.Fatalf("rank(%q) = %v, want %v", q, got, want)
			}
		}
	}
	check("pdf", 1)
	check("export pdf", 1)
	check("new", 0)
	check("save as", 5)
	check("copy", 3, 4)
	if got := rankMenuItems(menu, Text("zzzz")); len(got) != 0 {
		t.Errorf("zzzz = %v", got)
	}

	words := []menuItem{makeMenuItem("Save as PDF", []string{"File"}, ""), makeMenuItem("Save", []string{"File"}, "")}
	got := rankMenuItems(words, Text("save pdf"))
	if len(got) != 1 || got[0] != 0 {
		t.Errorf("word fallback = %v", got)
	}

	many := make([]menuItem, 250)
	for i := range many {
		many[i] = makeMenuItem("Window", []string{"View"}, "")
	}
	if got := rankMenuItems(many, Text("window")); len(got) != menuSearchResultLimit {
		t.Errorf("result cap = %d", len(got))
	}
}

func TestMenuSearchPlatformRejectsInvalidWindows(t *testing.T) {
	if items, hasBar := walkWin32Menu(0); len(items) != 0 || hasBar {
		t.Error("walkWin32Menu(0) should report no menu")
	}
	if invokeWin32Menu(0, makeMenuItem("Close", []string{"System"}, "")) {
		t.Error("invokeWin32Menu(0) should fail")
	}
	if items, hasBar := walkUiaMenu(0); len(items) != 0 || hasBar {
		t.Error("walkUiaMenu(0) should report no menu")
	}
	if invokeUiaMenu(0, nil, "Close") {
		t.Error("invokeUiaMenu(0) should fail")
	}
}

func TestMenuSearchScreenHeadless(t *testing.T) {
	saved := []any{
		menuTargetWindow, menuWalkTarget, menuIsWindow, menuWindowPID, menuProcessNameOf,
		menuActivateTarget, menuInvokeWin32Item, menuInvokeUIAItem,
	}
	defer func() {
		menuTargetWindow = saved[0].(func(*launcher) uintptr)
		menuWalkTarget = saved[1].(func(uintptr) ([]menuItem, bool))
		menuIsWindow = saved[2].(func(uintptr) bool)
		menuWindowPID = saved[3].(func(uintptr) uint32)
		menuProcessNameOf = saved[4].(func(uint32) string)
		menuActivateTarget = saved[5].(func(uintptr))
		menuInvokeWin32Item = saved[6].(func(uintptr, menuItem) bool)
		menuInvokeUIAItem = saved[7].(func(uintptr, []string, string) bool)
	}()

	target := uintptr(42)
	var walked uintptr
	menuTargetWindow = func(*launcher) uintptr { return target }
	menuIsWindow = func(h uintptr) bool { return h == 42 }
	menuWindowPID = func(uintptr) uint32 { return 7 }
	menuProcessNameOf = func(pid uint32) string { return "Notepad" }
	menuWalkTarget = func(h uintptr) ([]menuItem, bool) {
		walked = h
		return []menuItem{
			makeMenuItem("New", []string{"File"}, "Ctrl+N"),
			makeMenuItem("Save", []string{"File"}, "Ctrl+S"),
		}, true
	}

	l := testLauncher(t)
	l.apps.Set(installed())
	l.searchMenuItems()
	if sc := l.topScreen(); sc == nil || sc.title != "Menu Search" {
		t.Fatal("searchMenuItems did not push the screen")
	}
	l.query.Set("save")
	rs := l.filterResults()
	if len(rs) != 1 || rs[0].title != "File > Save" || rs[0].right != "Ctrl+S" {
		t.Fatalf("filtered menu rows = %+v", rs)
	}
	if walked != 42 {
		t.Fatalf("walked target = %d", walked)
	}

	// Activation focuses the target before hiding, then posts the command.
	var events []string
	hidden := false
	l.hide = func() { events = append(events, "hide"); hidden = true }
	menuActivateTarget = func(h uintptr) { events = append(events, "focus:"+strconv.Itoa(int(h))) }
	menuInvokeWin32Item = func(h uintptr, it menuItem) bool {
		events = append(events, "win32:"+it.Title)
		return true
	}
	l.runItem(rs[0])
	if !hidden || len(events) != 3 || events[0] != "focus:42" || events[1] != "hide" || events[2] != "win32:Save" {
		t.Fatalf("activation events = %v hidden=%v", events, hidden)
	}

	// Missing target / menu bar states.
	target = 0
	l.searchMenuItems()
	if rs := l.filterResults(); len(rs) != 1 || rs[0].title != "No application to search" {
		t.Fatalf("no target rows = %+v", rs)
	}
	target = 42
	menuWalkTarget = func(h uintptr) ([]menuItem, bool) { return nil, false }
	l.searchMenuItems()
	if rs := l.filterResults(); len(rs) != 1 || rs[0].title != "Notepad has no menu bar to search" {
		t.Fatalf("no bar rows = %+v", rs)
	}
	menuWalkTarget = func(h uintptr) ([]menuItem, bool) { return nil, true }
	l.searchMenuItems()
	if rs := l.filterResults(); len(rs) != 1 || rs[0].title != "No menu items found in Notepad" {
		t.Fatalf("no items rows = %+v", rs)
	}

	// UIA items invoke via a background worker.
	uiaItem := makeMenuItem("Close", []string{"System"}, "")
	uiaItem.UIA = true
	uiaDone := make(chan string, 1)
	menuInvokeUIAItem = func(h uintptr, parents []string, title string) bool {
		uiaDone <- strconv.Itoa(int(h)) + "|" + title
		return true
	}
	l.hide = func() {}
	menuWalkTarget = func(h uintptr) ([]menuItem, bool) { return []menuItem{uiaItem}, true }
	l.searchMenuItems()
	rs = l.filterResults()
	if len(rs) != 1 {
		t.Fatalf("uia rows = %+v", rs)
	}
	l.runItem(rs[0])
	select {
	case got := <-uiaDone:
		if got != "42|Close" {
			t.Fatalf("uia invoke = %q", got)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("uia invoke did not run")
	}
}
