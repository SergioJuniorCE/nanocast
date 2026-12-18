package main

// Menu search: paths, labels, snapshot policy and ranking of an app's menu
// items, ported from src/menusearch.h and the menu screen in src/main.cpp. The
// Win32 menu walk and UI Automation fallback live in platform files.

import (
	"math"
	"runtime"
	"slices"
	"strings"

	"github.com/egoist/mygo/ui"
)

const (
	menuSearchMaxDepth        = 20
	menuSearchItemLimit       = 2000 // shortcut: upstream keeps 4000 leaves; raise if huge menus must be whole
	menuSearchPerSubmenuLimit = 200
	menuSearchResultLimit     = 200
	menuSearchCommandID       = "nanocast:menu-search"
)

type menuLabel struct {
	Title    string
	Shortcut string
}

func menuTrim(s string) string { return strings.Trim(s, " \t\r\n") }

// parseMenuLabel parses Win32 menu text "&Save\tCtrl+S": & marks the access
// key, && is a literal &, and the shortcut follows the first tab.
func parseMenuLabel(raw string) menuLabel {
	tab := strings.IndexByte(raw, '\t')
	head := raw
	tail := ""
	if tab >= 0 {
		head = raw[:tab]
		tail = raw[tab+1:]
	}
	var title strings.Builder
	title.Grow(len(head))
	for i := 0; i < len(head); i++ {
		c := head[i]
		if c == '&' {
			if i+1 < len(head) && head[i+1] == '&' {
				title.WriteByte('&')
				i++
			}
		} else {
			title.WriteByte(c)
		}
	}
	return menuLabel{Title: menuTrim(title.String()), Shortcut: menuTrim(tail)}
}

type menuItem struct {
	Title     string
	Shortcut  string
	Path      string
	Parents   []string
	CommandID uint32
	System    bool
	UIA       bool
	titleText SearchText
	pathText  SearchText
}

func (it menuItem) joined(separator string) string {
	return strings.Join(append(append([]string(nil), it.Parents...), it.Title), separator)
}

func (it menuItem) ID() string { return it.joined("\x1f") }

func (it menuItem) Menu() string {
	if len(it.Parents) == 0 {
		return ""
	}
	return it.Parents[0]
}

func (it menuItem) MenuPath() string { return strings.Join(it.Parents, " > ") }

func (it menuItem) SubmenuPath() string {
	if len(it.Parents) <= 1 {
		return ""
	}
	return strings.Join(it.Parents[1:], " > ")
}

func (it *menuItem) build() {
	it.Path = it.joined(" > ")
	it.titleText = Text(it.Title)
	it.pathText = Text(it.Path)
}

func makeMenuItem(title string, parents []string, shortcut string) menuItem {
	item := menuItem{
		Title:    title,
		Parents:  append([]string(nil), parents...),
		Shortcut: shortcut,
	}
	item.build()
	return item
}

// menuIsEligible mirrors upstream MenuSearchItem.isEligible.
func menuIsEligible(title string, enabled, hidden, separator, canPress bool) bool {
	return enabled && !hidden && !separator && canPress && menuTrim(title) != ""
}

type menuNode struct {
	Title      string
	Shortcut   string
	Enabled    bool
	Hidden     bool
	Separator  bool
	CanPress   bool
	HasSubmenu bool
	CommandID  uint32
	System     bool
	UIA        bool
	Children   []menuNode
}

func collectMenuItems(roots []menuNode) []menuItem {
	return collectMenuItemsCancelled(roots, nil)
}

func collectMenuItemsCancelled(roots []menuNode, cancelled func() bool) []menuItem {
	var items []menuItem
	var trail []string
	seen := map[string]struct{}{}
	isCancelled := func() bool { return cancelled != nil && cancelled() }
	var collectNodes func(nodes []menuNode, depth int)
	collectNodes = func(nodes []menuNode, depth int) {
		if depth >= menuSearchMaxDepth {
			return
		}
		directLeaves := 0
		for _, node := range nodes {
			if isCancelled() || len(items) >= menuSearchItemLimit {
				return
			}
			if len(node.Children) == 0 {
				if depth > 0 && directLeaves >= menuSearchPerSubmenuLimit {
					continue
				}
				if !node.HasSubmenu &&
					menuIsEligible(node.Title, node.Enabled, node.Hidden, node.Separator, node.CanPress) {
					item := makeMenuItem(node.Title, trail, node.Shortcut)
					item.CommandID = node.CommandID
					item.System = node.System
					item.UIA = node.UIA
					if _, dup := seen[item.ID()]; !dup {
						seen[item.ID()] = struct{}{}
						items = append(items, item)
						directLeaves++
					}
				}
				continue
			}
			named := menuTrim(node.Title) != ""
			if named {
				trail = append(trail, node.Title)
			}
			collectNodes(node.Children, depth+1)
			if named {
				trail = trail[:len(trail)-1]
			}
		}
	}
	collectNodes(roots, 0)
	return items
}

func menuQueryUnits(query SearchText) []rune {
	if len(query.Units) > 0 {
		return query.Units
	}
	return []rune(query.Folded())
}

func menuQueryTerms(units []rune) []string {
	var terms []string
	var current []rune
	for _, c := range units {
		if c == ' ' || c == '\t' || c == '\r' || c == '\n' {
			if len(current) > 0 {
				terms = append(terms, string(current))
				current = current[:0]
			}
		} else {
			current = append(current, c)
		}
	}
	if len(current) > 0 {
		terms = append(terms, string(current))
	}
	return terms
}

// rankMenuItems is the port of MenuSearchQuery.rank over match.go: whole-query
// hits on title or path lead; otherwise every whitespace term must match the
// title. Ties order by path then title, case-insensitively.
func rankMenuItems(items []menuItem, query SearchText) []int {
	units := menuQueryUnits(query)
	if len(units) == 0 {
		return nil
	}
	type hit struct {
		hasQuality bool
		quality    int64
		termScore  int64
		index      int
	}
	length := len(units)
	terms := menuQueryTerms(units)
	hits := make([]hit, 0, len(items))
	for i := range items {
		item := &items[i]
		h := hit{index: i, quality: math.MinInt64}
		title, titleOK := Match(query, item.titleText)
		if titleOK && Accepts(title, length) {
			h.hasQuality = true
			h.quality = max(h.quality, title.Value())
		}
		path, pathOK := Match(query, item.pathText)
		if pathOK && Accepts(path, length) {
			h.hasQuality = true
			h.quality = max(h.quality, path.Value())
		}
		if !h.hasQuality {
			if len(terms) < 2 {
				continue
			}
			all := true
			var sum int64
			for _, term := range terms {
				termQuery := Text(term)
				o, ok := Match(termQuery, item.titleText)
				if !ok || !Accepts(o, len([]rune(term))) {
					all = false
					break
				}
				sum += min(o.Value(), int64(math.MaxInt32))
			}
			if !all {
				continue
			}
			h.termScore = min(sum, int64(math.MaxInt32))
		}
		hits = append(hits, h)
	}
	// stable sort by quality/termScore then case-insensitive path/title/index
	slices.SortStableFunc(hits, func(a, b hit) int {
		if a.hasQuality != b.hasQuality {
			if a.hasQuality {
				return -1
			}
			return 1
		}
		if a.hasQuality {
			if a.quality != b.quality {
				if a.quality > b.quality {
					return -1
				}
				return 1
			}
		} else if a.termScore != b.termScore {
			if a.termScore > b.termScore {
				return -1
			}
			return 1
		}
		ia, ib := &items[a.index], &items[b.index]
		if c := strings.Compare(strings.ToLower(ia.Path), strings.ToLower(ib.Path)); c != 0 {
			return c
		}
		if c := strings.Compare(strings.ToLower(ia.Title), strings.ToLower(ib.Title)); c != 0 {
			return c
		}
		if a.index < b.index {
			return -1
		}
		if a.index > b.index {
			return 1
		}
		return 0
	})
	found := make([]int, 0, min(len(hits), menuSearchResultLimit))
	for i := 0; i < len(hits) && len(found) < menuSearchResultLimit; i++ {
		found = append(found, hits[i].index)
	}
	return found
}

// Platform boundaries, swapped in tests.
var (
	menuTargetWindow    = func(l *launcher) uintptr { return l.previousWindow() }
	menuWalkTarget      = walkMenuTargetPlatform
	menuIsWindow        = menuIsWindowPlatform
	menuWindowPID       = menuWindowPIDPlatform
	menuProcessNameOf   = menuProcessNamePlatform
	menuActivateTarget  = activateMenuTargetPlatform
	menuInvokeWin32Item = invokeWin32Platform
	menuInvokeUIAItem   = invokeUIAItemPlatform
)

var (
	menuSearchCmdIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><line x1="4" y1="6" x2="20" y2="6"/><line x1="4" y1="12" x2="20" y2="12"/><line x1="4" y1="18" x2="20" y2="18"/></svg>`))
	menuSearchRowIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="4" width="18" height="16" rx="2"/><line x1="3" y1="10" x2="21" y2="10"/></svg>`))
)

func init() {
	registerFeature(feature{
		name: "menusearch",
		commands: func(l *launcher) []command {
			return []command{{
				id:       menuSearchCommandID,
				title:    "Search Menu Items",
				keywords: "menu menubar items command",
				icon:     menuSearchCmdIcon,
				keepOpen: true,
				run: func() error {
					l.searchMenuItems()
					return nil
				},
			}}
		},
	})
}

type menuSearchState struct {
	l          *launcher
	tick       *ui.Signal[int]
	target     uintptr
	appName    string
	reading    bool
	done       bool
	hasMenuBar bool
	menuItems  []menuItem
	gen        uint64
	closed     bool
}

func (l *launcher) searchMenuItems() {
	st := &menuSearchState{l: l, tick: ui.NewSignal(0)}
	sc := &screen{
		title:       "Menu Search",
		placeholder: "Search menu items\u2026",
		tick:        st.tick,
		items:       st.items,
		onClose:     st.close,
	}
	l.push(sc)
}

func (st *menuSearchState) close() {
	st.closed = true
	st.gen++
	st.menuItems = nil
	st.reading = false
	st.done = false
	st.target = 0
	st.appName = ""
}

func (st *menuSearchState) startWalk() {
	target := menuTargetWindow(st.l)
	if target == 0 || !menuIsWindow(target) {
		st.target = 0
		st.reading = false
		st.done = true
		return
	}
	st.target = target
	st.reading = true
	st.done = false
	st.hasMenuBar = false
	st.menuItems = nil
	st.gen++
	gen := st.gen
	if pid := menuWindowPID(target); pid != 0 {
		st.appName = menuProcessNameOf(pid)
	} else {
		st.appName = ""
	}
	if st.l.panel == nil {
		// Headless/test path: walk immediately without a background goroutine.
		runtime.LockOSThread()
		items, hasBar := menuWalkTarget(target)
		runtime.UnlockOSThread()
		st.reading = false
		st.done = true
		st.hasMenuBar = hasBar
		st.menuItems = items
		return
	}
	go func() {
		runtime.LockOSThread()
		defer runtime.UnlockOSThread()
		items, hasBar := menuWalkTarget(target)
		apply := func() {
			if st.closed || gen != st.gen {
				return
			}
			st.reading = false
			st.done = true
			st.hasMenuBar = hasBar
			st.menuItems = items
			st.tick.Update(func(v int) int { return v + 1 })
		}
		if st.l.panel != nil {
			st.l.panel.Update(apply)
		} else {
			apply()
		}
	}()
}

func menuInfoRow(key, title string) result {
	return result{key: key, kind: kindItem, title: title, keepOpen: true}
}

func (st *menuSearchState) activate(item menuItem) {
	target := st.target
	if target == 0 || !menuIsWindow(target) {
		return
	}
	// Restore and focus while the palette still owns the foreground; Windows
	// refuses SetForegroundWindow once the palette is hidden.
	menuActivateTarget(target)
	st.l.hide()
	if item.UIA {
		parents := append([]string(nil), item.Parents...)
		title := item.Title
		go func() {
			runtime.LockOSThread()
			defer runtime.UnlockOSThread()
			menuInvokeUIAItem(target, parents, title)
		}()
	} else {
		menuInvokeWin32Item(target, item)
	}
}

func (st *menuSearchState) items(q string) []result {
	if st.closed {
		return nil
	}
	if !st.reading && !st.done {
		st.startWalk()
	}
	if st.reading {
		return []result{menuInfoRow("menu:reading", "Reading menu\u2026")}
	}
	if st.target == 0 {
		return []result{menuInfoRow("menu:no-target", "No application to search")}
	}
	if !st.hasMenuBar {
		msg := "No menu bar to search"
		if st.appName != "" {
			msg = st.appName + " has no menu bar to search"
		}
		return []result{menuInfoRow("menu:no-bar", msg)}
	}
	if len(st.menuItems) == 0 {
		msg := "No menu items found"
		if st.appName != "" {
			msg = "No menu items found in " + st.appName
		}
		return []result{menuInfoRow("menu:empty", msg)}
	}
	var indices []int
	if q == "" {
		indices = make([]int, len(st.menuItems))
		for i := range indices {
			indices[i] = i
		}
	} else {
		indices = rankMenuItems(st.menuItems, Text(q))
	}
	out := make([]result, 0, len(indices))
	for _, idx := range indices {
		item := st.menuItems[idx]
		it := item
		out = append(out, result{
			key:      "menu:" + item.ID(),
			kind:     kindItem,
			title:    item.Path,
			right:    item.Shortcut,
			icon:     menuSearchRowIcon,
			keepOpen: true, // activate restores the target before hiding the panel
			run:      func() error { st.activate(it); return nil },
		})
	}
	return out
}
