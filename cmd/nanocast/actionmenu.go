package main

import (
	"log"
	"strings"

	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

// action is one entry in a row's Ctrl+K menu. Rows may carry their own
// through result.actions; built-in kinds get defaults from actionsFor.
type action struct {
	id    string // stable name for tests and callers
	label string
	icon  *ui.SVG
	keys  string // keycap labels, space separated ("Ctrl ↵")
	group int    // a divider separates neighbours from different groups
	run   func() error
}

// actionMenuEntry is one filtered, visible action row.
type actionMenuEntry struct {
	act     action
	ord     int // stable index in the unfiltered list, used as the For key
	idx     int // visible index, used for selection
	divider bool
}

var (
	actionOpenIcon   = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M15 3h6v6"/><path d="M10 14 21 3"/><path d="M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6"/></svg>`))
	actionShieldIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10Z"/></svg>`))
	actionFolderIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M4 20h16a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-7.93a2 2 0 0 1-1.66-.9l-.82-1.2A2 2 0 0 0 7.93 3H4a2 2 0 0 0-2 2v13c0 1.1.9 2 2 2Z"/></svg>`))
	actionCopyIcon   = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="14" height="14" x="8" y="8" rx="2"/><path d="M4 16c-1.1 0-2-.9-2-2V4c0-1.1.9-2 2-2h10c1.1 0 2 .9 2 2"/></svg>`))
	actionStarIcon   = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polygon points="12 2 15.09 8.26 22 9.27 17 14.14 18.18 21.02 12 17.77 5.82 21.02 7 14.14 2 9.27 8.91 8.26 12 2"/></svg>`))
	actionResetIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M3 12a9 9 0 1 0 3-6.7L3 8"/><path d="M3 3v5h5"/></svg>`))
	actionTrashIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M3 6h18"/><path d="M19 6v14c0 1-1 2-2 2H7c-1 0-2-1-2-2V6"/><path d="M8 6V4c0-1 1-2 2-2h4c1 0 2 1 2 2v2"/><line x1="10" x2="10" y1="11" y2="17"/><line x1="14" x2="14" y1="11" y2="17"/></svg>`))
)

var (
	actionPanelStyle = s.Of(
		s.Width(350), s.MaxHeight(420), s.Padding(0), s.Gap(0),
		s.Background(s.Hex("#2c2c30")), s.BorderWidth(1), s.BorderColor(s.Hex("#3c3c41")),
		s.Radius(12), s.Overflow(s.Clip),
		s.Shadow(s.BoxShadow{Y: 8, Blur: 24, Color: s.RGBA(0, 0, 0, 0.35)}),
	)
	actionHeaderStyle = s.Of(
		s.Height(30), s.Padding(0, 16), s.FontSize(12), s.TextColor(s.Hex("#8e8e93")),
		s.SingleLine(true), s.NoShrink(true),
	)
	actionScrollStyle  = s.Of(s.Padding(6), s.MaxHeight(330), s.NoShrink(true))
	actionRowStyle     = s.Of(s.Direction(s.Horizontal), s.Align(s.Center), s.Gap(10), s.Height(32), s.Padding(0, 10), s.Radius(6), s.Width(s.Fill), s.Hover(s.Background(s.RGBA(255, 255, 255, 0.05))))
	actionRowSelStyle  = s.Of(actionRowStyle, s.Background(s.Hex("#3e3e43")), s.Hover(s.Background(s.Hex("#3e3e43"))))
	actionRowLabel     = s.Of(s.Grow(1), s.SingleLine(true), s.FontSize(14), s.TextColor(s.Hex("#f5f5f5")))
	actionIconStyle    = s.Of(s.Width(16), s.Height(16), s.NoShrink(true), s.TextColor(s.Hex("#d1d1d6")))
	actionKeysStyle    = s.Of(s.Direction(s.Horizontal), s.Gap(4), s.Align(s.Center), s.NoShrink(true))
	actionKeyStyle     = s.Of(s.Padding(1, 6), s.Height(20), s.Radius(6), s.Background(s.RGBA(255, 255, 255, 0.10)), s.Align(s.Center), s.Justify(s.Center))
	actionKeyText      = s.Of(s.FontSize(11), s.TextColor(s.Hex("#c7c7cc")))
	actionEmptyStyle   = s.Of(s.Height(32), s.Padding(0, 16), s.FontSize(14), s.TextColor(s.Hex("#8e8e93")))
	actionDividerStyle = s.Of(s.Height(1), s.Width(s.Fill), s.Background(s.Hex("#3c3c41")), s.Margin(4, 0))
	actionSearchStyle  = s.Of(
		s.Height(40), s.Padding(0, 16), s.FontSize(12), s.Background(s.Transparent),
		s.BorderWidth(0), s.BorderColor(s.Transparent), s.Focused(s.BorderColor(s.Transparent)),
		s.PlaceholderColor(s.Hex("#6e6e73")),
	)
)

func actionPlain(label string) string {
	var b strings.Builder
	for i := 0; i < len(label); i++ {
		if label[i] == '&' {
			if i+1 < len(label) && label[i+1] == '&' {
				b.WriteByte('&')
				i++
			}
			continue
		}
		b.WriteByte(label[i])
	}
	return b.String()
}

func actionMetaEqual(a, b action) bool {
	return a.id == b.id && a.label == b.label && a.keys == b.keys && a.group == b.group && a.icon == b.icon
}

func actionsMetaEqual(a, b []action) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if !actionMetaEqual(a[i], b[i]) {
			return false
		}
	}
	return true
}

func actionEntriesEqual(a, b []actionMenuEntry) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if a[i].ord != b[i].ord || a[i].idx != b[i].idx || a[i].divider != b[i].divider || !actionMetaEqual(a[i].act, b[i].act) {
			return false
		}
	}
	return true
}

// filterActions returns the actions matching query, keeping their order and
// marking a divider where the group changes.
func filterActions(entries []action, query string) []actionMenuEntry {
	q := strings.TrimSpace(query)
	var qText SearchText
	var qLen int
	if q != "" {
		qText = Text(q)
		qLen = qText.Len()
	}
	var out []actionMenuEntry
	lastGroup := 0
	for i, act := range entries {
		label := actionPlain(act.label)
		if q != "" {
			o, hit := Match(qText, Text(label))
			if !hit || !Accepts(o, qLen) {
				continue
			}
		}
		divider := len(out) > 0 && act.group != lastGroup
		out = append(out, actionMenuEntry{act: act, ord: i, idx: len(out), divider: divider})
		lastGroup = act.group
	}
	return out
}

func (l *launcher) adminAction(res result) action {
	return action{id: "run-as-admin", label: "Run as Administrator", icon: actionShieldIcon, run: func() error {
		l.hide()
		return l.runAs(res.app)
	}}
}

func (l *launcher) actionsFor(res result) []action {
	var acts []action
	switch res.kind {
	case kindApp:
		app := res.app
		favLabel := "Add to Favorites"
		if l.isFavorite(app) {
			favLabel = "Remove from Favorites"
		}
		acts = []action{
			{id: "open", label: "Open", icon: actionOpenIcon, keys: "↵", group: 0, run: func() error {
				l.openResult(res)
				return nil
			}},
			l.adminAction(res),
			{id: "open-file-location", label: "Open File Location", icon: actionFolderIcon, group: 0, run: func() error {
				l.hide()
				return l.reveal(app)
			}},
			{id: "copy-name", label: "Copy Name", icon: actionCopyIcon, group: 1, run: func() error {
				l.hide()
				l.copyText(app.Name)
				return nil
			}},
			{id: "copy-app-id", label: "Copy App ID", icon: actionCopyIcon, group: 1, run: func() error {
				l.hide()
				l.copyText(app.ID)
				return nil
			}},
			{id: "copy-path", label: "Copy Path", icon: actionCopyIcon, group: 1, run: func() error {
				l.hide()
				l.copyText(app.Path)
				return nil
			}},
			{id: "toggle-favorite", label: favLabel, icon: actionStarIcon, group: 2, run: func() error {
				return l.toggleFavorite(app)
			}},
			{id: "reset-ranking", label: "Reset Ranking", icon: actionResetIcon, group: 2, run: func() error {
				l.resetRanking(res.key)
				return nil
			}},
			{id: "uninstall", label: "Uninstall", icon: actionTrashIcon, group: 3, run: func() error {
				l.hide()
				return l.uninstall(app)
			}},
		}
		return append(acts, res.actions...)
	case kindCommand:
		if len(res.actions) > 0 {
			return res.actions
		}
		acts = []action{{id: "open", label: "Open", icon: actionOpenIcon, keys: "↵", group: 0, run: func() error {
			l.openResult(res)
			return nil
		}}}
		return append(acts, res.actions...)
	case kindCalc:
		acts = []action{{id: "copy-answer", label: "Copy Answer", icon: actionCopyIcon, keys: "↵", group: 0, run: func() error {
			l.openResult(res)
			return nil
		}}}
		if res.calcDisplay != "" {
			acts = append(acts, action{id: "copy-answer-grouped", label: "Copy with grouping", icon: actionCopyIcon, group: 0, run: func() error {
				l.hide()
				l.copyText(res.calcDisplay)
				return nil
			}})
		}
		return append(acts, res.actions...)
	case kindItem:
		if len(res.actions) > 0 {
			return res.actions
		}
		if res.run != nil || res.action != "" {
			label := res.action
			if label == "" {
				label = "Open"
			}
			return []action{{id: "open", label: label, keys: "↵", group: 0, run: func() error {
				l.runItem(res)
				return nil
			}}}
		}
	}
	return res.actions
}

func (l *launcher) resetRanking(key string) {
	if _, ok := l.table[key]; !ok {
		return
	}
	delete(l.table, key)
	if l.rankPath != "" {
		if err := SaveRanking(l.table, l.rankPath); err != nil {
			log.Print(err)
		}
	}
	if l.rankTick != nil {
		l.rankTick.Update(func(v int) int { return v + 1 })
	}
}

func (l *launcher) openActionMenu() {
	if l.actionOpen == nil || l.results == nil {
		return
	}
	res, _ := l.selected()
	if res.key == "" {
		return
	}
	acts := l.actionsFor(res)
	if len(acts) == 0 {
		return
	}
	l.actionTitle = res.title
	l.actionEntries.Set(acts)
	l.actionQuery.Set("")
	l.actionChosen.Set(0)
	l.actionOpen.Set(true)
}

func (l *launcher) closeActionMenu() {
	if l.actionOpen != nil && l.actionOpen.Peek() {
		l.actionOpen.Set(false)
	}
	if l.actionQuery != nil {
		l.actionQuery.Set("")
	}
}

func (l *launcher) toggleActionMenu() {
	if sc := l.topScreen(); sc != nil && sc.body != nil {
		return // extension views show their own ActionPanel on Ctrl+K
	}
	if l.actionOpen != nil && l.actionOpen.Peek() {
		l.closeActionMenu()
		return
	}
	l.openActionMenu()
}

func (l *launcher) moveAction(by int) {
	entries := l.actionShown.Peek()
	n := len(entries)
	if n == 0 {
		return
	}
	cur := l.actionChosen.Peek()
	cur = ((cur+by)%n + n) % n
	l.actionChosen.Set(cur)
	if cur >= 0 && cur < len(l.actionRows) && l.actionRows[cur].Valid() {
		l.actionRows[cur].ScrollIntoView(ui.ScrollIntoViewOptions{NearestContainer: true})
	}
}

func (l *launcher) runSelectedAction() {
	entries := l.actionShown.Peek()
	if len(entries) == 0 {
		return
	}
	idx := l.actionChosen.Peek()
	if idx < 0 || idx >= len(entries) {
		return
	}
	l.runAction(entries[idx].act)
}

func (l *launcher) runAction(act action) {
	l.closeActionMenu()
	if act.run == nil {
		return
	}
	if err := act.run(); err != nil {
		log.Printf("action %s: %v", act.label, err)
	}
}

func actionKeycapView(text string) {
	ui.Box().Style(actionKeyStyle).Children(func() {
		ui.Text(text).Style(actionKeyText)
	})
}

func (l *launcher) actionMenuView(panel ui.Element) {
	panel.Style(actionPanelStyle)
	ui.Text(func() string { return l.actionTitle }).Style(actionHeaderStyle)
	ui.Show(func() bool { return len(l.actionShown.Get()) == 0 }, func() {
		ui.Text("No actions").Style(actionEmptyStyle)
	})
	ui.Show(func() bool { return len(l.actionShown.Get()) > 0 }, func() {
		l.actionRows = nil
		ui.ScrollView().Style(actionScrollStyle).Children(func() {
			ui.For(l.actionShown, func(e actionMenuEntry) int { return e.ord }, func(e actionMenuEntry) {
				if e.divider {
					ui.Box().Style(actionDividerStyle)
				}
				row := ui.Row().Style(s.Dynamic(func() s.Attr {
					if l.actionChosen.Get() == e.idx {
						return actionRowSelStyle
					}
					return actionRowStyle
				})).OnClick(func() {
					l.actionChosen.Set(e.idx)
					l.runAction(e.act)
				})
				row.Children(func() {
					if e.act.icon != nil {
						ui.Icon(e.act.icon).Style(actionIconStyle)
					} else {
						ui.Box().Style(s.Width(16), s.Height(16))
					}
					ui.Text(actionPlain(e.act.label)).Style(actionRowLabel)
					if e.act.keys != "" {
						ui.Row().Style(actionKeysStyle).Children(func() {
							for _, key := range paletteSplitKeys(e.act.keys) {
								actionKeycapView(key)
							}
						})
					}
				})
				for len(l.actionRows) <= e.idx {
					l.actionRows = append(l.actionRows, ui.Element{})
				}
				l.actionRows[e.idx] = row
			})
		})
	})
	ui.Box().Style(actionDividerStyle)
	ui.TextInput(l.actionQuery).
		Placeholder("Search for actions...").
		OnSubmit(func() { l.runSelectedAction() }).
		OnChange(func() { l.actionChosen.Set(0) }).
		Label("Search actions").
		Style(actionSearchStyle).
		OnKey(func(k ui.KeyEvent) bool {
			switch {
			case k.Mods == 0 && k.Key == ui.KeyEscape:
				l.closeActionMenu()
				return true
			case k.Mods == 0 && k.Key == ui.KeyUp:
				l.moveAction(-1)
				return true
			case k.Mods == 0 && k.Key == ui.KeyDown:
				l.moveAction(1)
				return true
			case k.Mods == 0 && k.Key == ui.KeyEnter:
				l.runSelectedAction()
				return true
			case k.Mods == ui.Ctrl && k.Key == ui.KeyK:
				l.closeActionMenu()
				return true
			}
			return false
		}).
		AutoFocus()
}
