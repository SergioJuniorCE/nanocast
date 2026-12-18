package main

import (
	"strings"

	"github.com/egoist/mygo"
)

// Home screen sections shown while the query is empty, after Tinycast/NanoCast:
// [Favorites], then recently opened items, then a few starting commands.
var paletteSuggestions = []struct{ id, title string }{
	{"nanocast:clipboard", "Clipboard History"},
	{"nanocast:files", "Search Files"},
	{"nanocast:window", "Switch Windows"},
	{"nanocast:quick-ai", "Quick AI"},
	{"nanocast:emoji", "Search Emoji"},
	{"nanocast:settings", "NanoCast Settings"},
}

const (
	homeRecentLimit     = 5
	homeSuggestionLimit = 4
)

// paletteIDSuffix returns the part after the last colon, so "nanocast:clipboard"
// can match a Go command registered as "feature:clipboard" or "clipboard".
func paletteIDSuffix(s string) string {
	if i := strings.LastIndexByte(s, ':'); i >= 0 && i+1 < len(s) {
		return s[i+1:]
	}
	return s
}

func paletteIDMatches(id, target string) bool {
	if strings.EqualFold(id, target) {
		return true
	}
	a, b := paletteIDSuffix(id), paletteIDSuffix(target)
	return a != "" && b != "" && strings.EqualFold(a, b)
}

func (l *launcher) resolveHomeTarget(entries []appEntry, target, title string) (result, bool) {
	if target != "" {
		for i := range entries {
			app := entries[i].app
			if strings.EqualFold(app.ID, target) || strings.EqualFold(app.Name, target) {
				return entries[i].res, true
			}
		}
		for i := range l.commands {
			cmd := &l.commands[i]
			if paletteIDMatches(cmd.id, target) || strings.EqualFold(cmd.title, target) {
				return cmd.res, true
			}
		}
	}
	if title != "" {
		for i := range entries {
			if strings.EqualFold(entries[i].app.Name, title) {
				return entries[i].res, true
			}
		}
		for i := range l.commands {
			cmd := &l.commands[i]
			if strings.EqualFold(cmd.title, title) || paletteIDMatches(cmd.id, title) {
				return cmd.res, true
			}
		}
	}
	return result{}, false
}

func (l *launcher) resolveHomeKey(entries []appEntry, key string) (result, bool) {
	for i := range entries {
		if entries[i].key == key {
			return entries[i].res, true
		}
	}
	for i := range l.commands {
		if l.commands[i].id == key {
			return l.commands[i].res, true
		}
	}
	// C++ resolveRow also accepts an app ID or display name and a command
	// name, which older ranking entries may use.
	return l.resolveHomeTarget(entries, key, "")
}

// homeResults builds the empty-query rows: Favorites, Recent (at most 5), and
// Suggestions (at most 4). It returns nil when there is nothing to show, so
// the caller can fall back to the full app/command list.
func (l *launcher) homeResults(entries []appEntry) []result {
	if len(l.favorites) == 0 && len(l.table) == 0 && len(l.commands) == 0 && len(entries) == 0 {
		return nil
	}
	var out []result
	seen := map[string]bool{}
	labeled := map[string]bool{}
	add := func(res result, ok bool, section string) bool {
		if !ok || seen[res.key] {
			return false
		}
		seen[res.key] = true
		if !labeled[section] {
			res.section = section
			labeled[section] = true
		}
		out = append(out, res)
		return true
	}
	for _, target := range l.favorites {
		res, ok := l.resolveHomeTarget(entries, target, "")
		add(res, ok, "Favorites")
	}
	recent := 0
	for _, key := range MostRecent(l.table) {
		if recent >= homeRecentLimit {
			break
		}
		res, ok := l.resolveHomeKey(entries, key)
		if add(res, ok, "Recent") {
			recent++
		}
	}
	suggested := 0
	for _, s := range paletteSuggestions {
		if suggested >= homeSuggestionLimit {
			break
		}
		res, ok := l.resolveHomeTarget(entries, s.id, s.title)
		if add(res, ok, "Suggestions") {
			suggested++
		}
	}
	return out
}

func (l *launcher) isFavorite(app mygo.InstalledApp) bool {
	for _, target := range l.favorites {
		if strings.EqualFold(target, app.ID) || strings.EqualFold(target, app.Name) {
			return true
		}
	}
	return false
}

func (l *launcher) toggleFavorite(app mygo.InstalledApp) error {
	path := paletteSettingsPath(l.configDir)
	if err := paletteWriteFavorite(path, app.Name, app.ID, !l.isFavorite(app)); err != nil {
		return err
	}
	reloadSettingsFile() // settings.go's cache and listeners see the new [Favorites]
	l.reloadUserLists()
	if l.rankTick != nil {
		l.rankTick.Update(func(v int) int { return v + 1 })
	}
	return nil
}

// rowHotkey returns the [Hotkeys] text bound to the row's app or command,
// matching C++ rowHotkey: an app by its ID or case-blind name, a command or
// feature row by its ID.
func (l *launcher) rowHotkey(res result) string {
	var id, name string
	switch res.kind {
	case kindApp:
		id, name = res.app.ID, res.app.Name
	case kindCommand:
		id = res.key
		if cmd := l.commandByID(res.key); cmd != nil {
			id = cmd.id
		}
	case kindItem:
		id = res.key
	default:
		return ""
	}
	for i, target := range l.hotkeyTargets {
		if i >= len(l.hotkeyKeys) {
			break
		}
		if (id != "" && target == id) || (res.kind == kindApp && name != "" && strings.EqualFold(target, name)) {
			return l.hotkeyKeys[i]
		}
	}
	return ""
}

// paletteSplitKeys turns "Ctrl+Alt+T" or "Ctrl ↵" into keycap labels.
func paletteSplitKeys(s string) []string {
	var out []string
	for _, part := range strings.FieldsFunc(s, func(r rune) bool {
		return r == '+' || r == ' ' || r == '\t' || r == '\r' || r == '\n'
	}) {
		if part != "" {
			out = append(out, part)
		}
	}
	return out
}
