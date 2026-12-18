package main

import (
	"slices"
	"strings"

	"github.com/egoist/mygo"
)

// Uninstall app action ported from NanoCast's src/actions.h. The Ctrl+K popover
// belongs to another file; this exposes uninstallApp and an "Uninstall <app>"
// root-query flow.
type uninstallEntry struct {
	displayName     string
	installLocation string
	uninstallString string
}

func uninstallTrim(s string) string {
	return strings.Trim(s, " \t\r\n")
}

func uninstallNormalizeLocation(s string) string {
	out := []rune(uninstallTrim(s))
	for i, c := range out {
		if c == '/' {
			out[i] = '\\'
		} else if c >= 'A' && c <= 'Z' {
			out[i] = c - 'A' + 'a'
		}
	}
	for len(out) > 0 && out[len(out)-1] == '\\' {
		out = out[:len(out)-1]
	}
	return string(out)
}

// uninstallFindEntry matches DisplayName first, then the longest InstallLocation
// containing the hint. Entries without UninstallString are skipped.
func uninstallFindEntry(entries []uninstallEntry, appName, locationHint string) int {
	name := uninstallTrim(appName)
	if name != "" {
		for i, e := range entries {
			if uninstallTrim(e.uninstallString) == "" {
				continue
			}
			if strings.EqualFold(uninstallTrim(e.displayName), name) {
				return i
			}
		}
	}
	hint := uninstallNormalizeLocation(locationHint)
	if hint != "" {
		best, bestLen := -1, 0
		for i, e := range entries {
			if uninstallTrim(e.uninstallString) == "" {
				continue
			}
			loc := uninstallNormalizeLocation(e.installLocation)
			if loc == "" || len(loc) < bestLen {
				continue
			}
			contains := hint == loc || (len(hint) > len(loc) && strings.HasPrefix(hint, loc) && hint[len(loc)] == '\\')
			if contains {
				best, bestLen = i, len(loc)
			}
		}
		if best >= 0 {
			return best
		}
	}
	return -1
}

// uninstallIsPackagedID reports whether an app is packaged (UWP/MSIX), whose
// AppUserModelID has the form PackageFamilyName!AppId.
func uninstallIsPackagedID(appID string) bool {
	return strings.ContainsRune(appID, '!')
}

// Swapped in tests so no dialog, registry scan or uninstaller runs there.
var (
	uninstallConfirm        = uninstallConfirmDialog
	uninstallCollectEntries = uninstallCollect
	uninstallRunString      = uninstallRunCommand
	uninstallOpenSettings   = func() error { return mygo.Shell.OpenExternal("ms-settings:appsfeatures") }
)

func uninstallApp(app mygo.InstalledApp) error {
	if !uninstallConfirm(app.Name) {
		return nil
	}
	command := ""
	if !uninstallIsPackagedID(app.ID) {
		entries := uninstallCollectEntries()
		if i := uninstallFindEntry(entries, app.Name, app.ID); i >= 0 {
			command = entries[i].uninstallString
		}
	}
	if !uninstallRunString(command) {
		return uninstallOpenSettings()
	}
	return nil
}

// --- "Uninstall <app>" root-query flow ---

func uninstallResults(l *launcher, query string) []result {
	const prefix = "uninstall "
	trimmed := strings.TrimSpace(query)
	if len(trimmed) < len(prefix) || !strings.EqualFold(trimmed[:len(prefix)], prefix) {
		return nil
	}
	arg := strings.TrimSpace(trimmed[len(prefix):])
	if arg == "" {
		return nil
	}
	apps := l.apps.Peek()
	if len(apps) == 0 {
		return nil
	}
	q := Text(arg)
	qLen := q.Len()
	lowerArg := strings.ToLower(arg)
	type candidate struct {
		app   mygo.InstalledApp
		score int64
		order int
	}
	var matches []candidate
	for i, app := range apps {
		score := int64(-1 << 62)
		if o, ok := Match(q, Text(app.Name)); ok && Accepts(o, qLen) {
			score = o.Value()
		}
		if strings.Contains(strings.ToLower(app.Name), lowerArg) && score < 0 {
			score = 0 // substring match still offers the app
		}
		if score >= 0 {
			matches = append(matches, candidate{app: app, score: score, order: i})
		}
	}
	if len(matches) == 0 {
		return nil
	}
	slices.SortStableFunc(matches, func(a, b candidate) int {
		if a.score != b.score {
			if a.score > b.score {
				return -1
			}
			return 1
		}
		if c := naturalCompare(a.app.Name, b.app.Name); c != 0 {
			return c
		}
		return a.order - b.order
	})
	if len(matches) > 8 {
		matches = matches[:8]
	}
	var out []result
	for _, m := range matches {
		app := m.app
		key := "uninstall:" + app.Path
		if app.Path == "" {
			key = "uninstall:" + app.ID
		}
		row := result{
			key: key, kind: kindItem, title: "Uninstall " + app.Name, right: "Application",
			action: "Uninstall",
			run:    func() error { return uninstallApp(app) },
		}
		if len(out) == 0 {
			row.section = "Uninstall"
		}
		out = append(out, row)
	}
	return out
}

func init() {
	registerFeature(feature{name: "uninstall", results: uninstallResults})
}
