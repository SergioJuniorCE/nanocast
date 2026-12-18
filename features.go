package main

import (
	"log"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

// feature is one NanoCast feature (clipboard history, snippets, window
// management…). Each feature lives in its own file(s) and registers itself
// from init() with registerFeature, so features never edit main.go or view.go.
// Every hook is optional.
type feature struct {
	name string
	// commands are static palette entries, ranked and searched like apps.
	commands func(l *launcher) []command
	// results adds rows for a non-empty root query (calculator-style
	// answers, weather). Give the first row a section label. Runs on the
	// main thread on every keystroke: keep it fast, never block.
	results func(l *launcher, q string) []result
	// afterResults adds rows after apps and commands for a non-empty root
	// query (fallback rows). Give the first row a section label.
	afterResults func(l *launcher, q string) []result
	// start runs once on the main thread after the app is ready and not in
	// --measure mode (hooks, watchers, tray items). Start goroutines for slow work.
	start func(l *launcher)
	// trayItems adds items to the tray menu (before the final separator and Quit).
	trayItems func(l *launcher) []*mygo.MenuItem
}

var features []feature

func registerFeature(f feature) { features = append(features, f) }

// screen is a sub-view pushed over the root palette (Clipboard History,
// Emoji, a window switcher…). It reuses the palette's search field, list and
// footer: items is recomputed when the query or tick changes.
type screen struct {
	title       string // shown beside the search field as a breadcrumb
	placeholder string
	// password masks the search field, for passphrase prompts.
	password bool
	items    func(q string) []result
	// tick, when set, re-runs items on change: bump it when data arrives
	// from a goroutine (through l.panel.Update).
	tick *ui.Signal[int]
	// keys handles extra shortcuts while this screen is on top (Ctrl+Enter,
	// Ctrl+1–0…). It returns true when it took the key.
	keys func(mods ui.Modifiers, key ui.Key) bool
	// body, when set, replaces the default results list: extension views
	// (List, Detail, Form, Grid) build their own content and keys.
	body func()
	// textKey, when set, sees keys pressed in the search field before it
	// takes them (Grid's left/right arrows, ActionPanel's menu keys).
	textKey func(ui.TextKey) bool
	// onClose runs when the screen is popped or the panel hides.
	onClose func()
}

// screenKey offers a shortcut to the top screen's keys handler.
func (l *launcher) screenKey(mods ui.Modifiers, key ui.Key) bool {
	if sc := l.topScreen(); sc != nil && sc.keys != nil {
		return sc.keys(mods, key)
	}
	return false
}

// push shows sc over the current view with an empty query.
func (l *launcher) push(sc *screen) {
	l.screens.Update(func(st []*screen) []*screen { return append(append([]*screen(nil), st...), sc) })
	l.resetQuery()
}

// pop closes the top screen. It reports whether there was one.
func (l *launcher) pop() bool {
	st := l.screens.Peek()
	if len(st) == 0 {
		return false
	}
	top := st[len(st)-1]
	l.screens.Set(st[: len(st)-1 : len(st)-1])
	if top.onClose != nil {
		top.onClose()
	}
	l.resetQuery()
	return true
}

// popAll closes every screen, as the panel hides.
func (l *launcher) popAll() {
	for l.pop() {
	}
}

func (l *launcher) topScreen() *screen {
	st := l.screens.Get()
	if len(st) == 0 {
		return nil
	}
	return st[len(st)-1]
}

// screenResults is filterResults for a pushed screen.
func (l *launcher) screenResults(sc *screen, q string) []result {
	if sc.tick != nil {
		_ = sc.tick.Get()
	}
	return sc.items(q)
}

// featureCommands collects every registered feature's commands.
func (l *launcher) featureCommands() []command {
	var out []command
	for _, f := range features {
		if f.commands != nil {
			out = append(out, f.commands(l)...)
		}
	}
	return out
}

// featureResults collects every feature's rows for a root query.
func (l *launcher) featureResults(q string) []result {
	var out []result
	for _, f := range features {
		if f.results != nil {
			out = append(out, f.results(l, q)...)
		}
	}
	return out
}

// featureTrayItems collects every registered feature's tray items.
func (l *launcher) featureTrayItems() []*mygo.MenuItem {
	var out []*mygo.MenuItem
	for _, f := range features {
		if f.trayItems != nil {
			out = append(out, f.trayItems(l)...)
		}
	}
	return out
}

// featureAfterResults collects every registered feature's trailing rows.
func (l *launcher) featureAfterResults(q string) []result {
	var out []result
	for _, f := range features {
		if f.afterResults != nil {
			out = append(out, f.afterResults(l, q)...)
		}
	}
	return out
}

func (l *launcher) startFeatures() {
	for _, f := range features {
		if f.start != nil {
			func() {
				defer func() {
					if r := recover(); r != nil {
						log.Printf("feature %s start: %v", f.name, r)
					}
				}()
				f.start(l)
			}()
		}
	}
}

// runItem runs a kindItem row: it hides the panel first unless the row keeps
// it open (rows that push a screen or edit in place).
func (l *launcher) runItem(res result) {
	if !res.keepOpen {
		l.hide()
	}
	if res.record {
		l.record(res.key)
	}
	if res.run == nil {
		return
	}
	if err := res.run(); err != nil {
		log.Printf("%s: %v", res.title, err)
	}
}
