package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func actionLabels(acts []action) []string {
	out := make([]string, len(acts))
	for i, a := range acts {
		out[i] = a.label
	}
	return out
}

func TestActionsForKinds(t *testing.T) {
	l := testLauncher(t)
	app := installed()[1] // Visual Studio Code
	acts := l.actionsFor(result{key: "app:" + app.Path, kind: kindApp, title: app.Name, app: app})
	labels := actionLabels(acts)
	for _, want := range []string{"Open", "Run as Administrator", "Open File Location", "Copy Name", "Copy App ID", "Copy Path", "Add to Favorites", "Reset Ranking", "Uninstall"} {
		found := false
		for _, got := range labels {
			if got == want {
				found = true
				break
			}
		}
		if !found {
			t.Errorf("app actions %v missing %q", labels, want)
		}
	}
	if acts[0].keys != "↵" || acts[0].group != 0 {
		t.Errorf("open action = %+v", acts[0])
	}
	if last := acts[len(acts)-1]; last.label != "Uninstall" || last.group != 3 {
		t.Errorf("uninstall action = %+v", last)
	}

	cmd := l.commands[0]
	cacts := l.actionsFor(cmd.res)
	if len(cacts) != 1 || cacts[0].label != "Open" || cacts[0].keys != "↵" {
		t.Errorf("command actions = %v", actionLabels(cacts))
	}
	cacts = l.actionsFor(result{key: "calc", kind: kindCalc, calcVal: "4"})
	if len(cacts) != 1 || cacts[0].label != "Copy Answer" {
		t.Errorf("calc actions = %v", actionLabels(cacts))
	}

	// A feature row can carry its own actions, and gets a generic primary one otherwise.
	custom := result{key: "item:1", kind: kindItem, title: "Item", action: "Paste", actions: []action{
		{id: "one", label: "First", group: 0},
		{id: "two", label: "Second", group: 1},
	}}
	if got := l.actionsFor(custom); len(got) != 2 || got[1].group != 1 {
		t.Errorf("custom actions = %+v", got)
	}
	plain := result{key: "item:2", kind: kindItem, title: "Plain", action: "Paste", run: func() error { return nil }}
	if got := l.actionsFor(plain); len(got) != 1 || got[0].label != "Paste" || got[0].keys != "↵" {
		t.Errorf("default item action = %+v", got)
	}
}

func TestActionFilteringAndGroups(t *testing.T) {
	l := testLauncher(t)
	app := installed()[1]
	acts := l.actionsFor(result{key: "app:" + app.Path, kind: kindApp, title: app.Name, app: app})
	all := filterActions(acts, "")
	if len(all) != len(acts) {
		t.Fatalf("empty filter returned %d of %d", len(all), len(acts))
	}
	var dividers int
	for _, e := range all {
		if e.divider {
			dividers++
		}
	}
	if dividers != 3 {
		t.Errorf("dividers = %d, want 3 (run | copy | manage | destructive)", dividers)
	}
	copyOnly := filterActions(acts, "copy")
	if len(copyOnly) != 3 {
		t.Fatalf("copy filter = %v", actionLabels(actionsOf(copyOnly)))
	}
	for _, e := range copyOnly {
		if e.divider {
			t.Errorf("filtered copy results should share a group: %+v", e)
		}
	}
	if got := filterActions(acts, "zzz"); len(got) != 0 {
		t.Errorf("zzz filter = %v", actionLabels(actionsOf(got)))
	}
	loc := filterActions(acts, "file loc")
	if len(loc) != 1 || loc[0].act.id != "open-file-location" {
		t.Errorf("file loc filter = %v", actionLabels(actionsOf(loc)))
	}
}

func actionsOf(es []actionMenuEntry) []action {
	out := make([]action, len(es))
	for i, e := range es {
		out[i] = e.act
	}
	return out
}

func TestActionMenuKeyboardFlow(t *testing.T) {
	l := testLauncher(t)
	hidden, copied := 0, ""
	var ranUI string
	l.hide = func() { hidden++ }
	l.copyText = func(s string) { copied = s }
	t.Cleanup(func() {})

	tt := ui.NewTester(l.view, width, height)
	l.apps.Set(installed())
	tt.Frame()
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Type("vsc")
	tt.Frame()
	tt.Key(ui.Ctrl, ui.KeyK)
	tt.Frame()
	if !l.actionOpen.Peek() {
		t.Fatal("Ctrl+K did not open the action menu")
	}
	if !tt.HasText("Visual Studio Code") || !tt.HasText("Run as Administrator") || !tt.HasText("Uninstall") {
		t.Fatalf("action menu texts missing: %v", tt.Texts())
	}
	if !tt.HasText("Search for actions...") && !tt.HasText("Search actions") {
		t.Fatalf("action search placeholder missing: %v", tt.Texts())
	}
	if !tt.Focused("Search actions") {
		t.Fatalf("action search field not focused, texts %v", tt.Texts())
	}
	// Typing filters the actions; the list keeps its groups and resets selection.
	tt.Type("copy name")
	tt.Frame()
	if tt.HasText("Uninstall") || tt.HasText("Run as Administrator") {
		t.Fatalf("filtering left other actions: %v", tt.Texts())
	}
	if !tt.HasText("Copy Name") {
		t.Fatalf("filtered action missing: %v", tt.Texts())
	}
	if l.actionChosen.Peek() != 0 {
		t.Errorf("filter chose %d, want 0", l.actionChosen.Peek())
	}
	tt.Key(0, ui.KeyEnter)
	tt.Frame()
	if copied != "Visual Studio Code" || hidden != 1 {
		t.Errorf("Copy Name copied %q, hidden %d", copied, hidden)
	}
	if l.actionOpen.Peek() {
		t.Error("action menu stayed open after choosing")
	}

	// Escape closes the action menu without clearing the palette query.
	tt.Key(ui.Ctrl, ui.KeyK)
	tt.Frame()
	if !l.actionOpen.Peek() {
		t.Fatal("Ctrl+K on vsc did not open the action menu")
	}
	tt.Key(0, ui.KeyEscape)
	tt.Frame()
	if l.actionOpen.Peek() || l.query.Peek() != "vsc" {
		t.Errorf("Escape: open=%v query=%q", l.actionOpen.Peek(), l.query.Peek())
	}

	// Arrow keys wrap and choose the next action; Enter opens the app.
	tt.Key(ui.Ctrl, ui.KeyK)
	tt.Frame()
	tt.Key(0, ui.KeyUp) // wraps to last action (Uninstall)
	tt.Frame()
	if got := l.actionChosen.Peek(); got != len(filterActions(l.actionEntries.Peek(), ""))-1 {
		t.Errorf("Up wrapped to %d", got)
	}
	tt.Key(0, ui.KeyDown) // back to Open
	tt.Frame()
	if got := l.actionChosen.Peek(); got != 0 {
		t.Errorf("Down wrapped to %d, want 0", got)
	}
	l.launch = func(a mygo.InstalledApp) error { ranUI = a.Name; return nil }
	tt.Key(0, ui.KeyEnter)
	tt.Frame()
	if ranUI != "Visual Studio Code" || hidden != 2 {
		t.Errorf("Open ran %q, hidden %d", ranUI, hidden)
	}

	// Clicking the footer Actions control opens the menu too.
	tt.Click("Actions")
	tt.Frame()
	if !l.actionOpen.Peek() {
		t.Fatal("clicking Actions did not open the menu")
	}
	tt.Key(ui.Ctrl, ui.KeyK)
	tt.Frame()
	if l.actionOpen.Peek() {
		t.Error("Ctrl+K did not toggle the action menu closed")
	}
}

func TestActionAppHooksAndFavorite(t *testing.T) {
	l := testLauncher(t)
	var ranAs, revealed, uninstalled string
	l.hide = func() {}
	l.copyText = func(string) {}
	l.runAs = func(a mygo.InstalledApp) error { ranAs = a.Name; return nil }
	l.reveal = func(a mygo.InstalledApp) error { revealed = a.Name; return nil }
	l.uninstall = func(a mygo.InstalledApp) error { uninstalled = a.Name; return nil }

	tt := ui.NewTester(l.view, width, height)
	l.apps.Set(installed())
	tt.Frame()
	tt.Focus("Search apps")
	tt.Type("vsc")
	tt.Frame()

	run := func(query string) {
		t.Helper()
		tt.Key(ui.Ctrl, ui.KeyK)
		tt.Frame()
		tt.Type(query)
		tt.Frame()
		tt.Key(0, ui.KeyEnter)
		tt.Frame()
	}
	run("administrator")
	if ranAs != "Visual Studio Code" {
		t.Errorf("runAs got %q", ranAs)
	}
	run("file location")
	if revealed != "Visual Studio Code" {
		t.Errorf("reveal got %q", revealed)
	}
	run("uninstall")
	if uninstalled != "Visual Studio Code" {
		t.Errorf("uninstall got %q", uninstalled)
	}

	// Add to Favorites writes settings.ini and switches the menu label.
	run("favorites")
	text := paletteReadFile(filepath.Join(l.configDir, "settings.ini"))
	if !strings.Contains(text, "[Favorites]") || !strings.Contains(text, "1=Visual Studio Code") {
		t.Fatalf("settings.ini after favorite:\n%s", text)
	}
	if !l.isFavorite(installed()[1]) {
		t.Error("app not reported as favorite")
	}
	tt.Key(ui.Ctrl, ui.KeyK)
	tt.Frame()
	if !tt.HasText("Remove from Favorites") {
		t.Errorf("menu did not show Remove from Favorites: %v", tt.Texts())
	}
	tt.Key(0, ui.KeyEscape)
	tt.Frame()

	// Reset Ranking clears the frecency entry and saves.
	VisitOpen(l.table, "app:/Visual Studio Code", "", l.now())
	run("reset ranking")
	if _, ok := l.table["app:/Visual Studio Code"]; ok {
		t.Error("Reset Ranking left the entry in the table")
	}
}

func TestFeatureRowActions(t *testing.T) {
	saved := features
	defer func() { features = saved }()
	ran := ""
	features = []feature{{name: "custom", results: func(_ *launcher, q string) []result {
		if q != "thing" {
			return nil
		}
		return []result{{
			key: "custom:thing", section: "Custom", kind: kindItem, title: "Thing", keepOpen: true,
			actions: []action{
				{id: "a1", label: "Do Thing", group: 0, run: func() error { ran = "a1"; return nil }},
				{id: "a2", label: "Other Thing", group: 1, run: func() error { ran = "a2"; return nil }},
			},
		}}
	}}}
	l := testLauncher(t)
	l.hide = func() {}
	tt := ui.NewTester(l.view, width, height)
	l.apps.Set(installed())
	tt.Frame()
	tt.Focus("Search apps")
	tt.Type("thing")
	tt.Frame()
	tt.Key(ui.Ctrl, ui.KeyK)
	tt.Frame()
	if !tt.HasText("Do Thing") || !tt.HasText("Other Thing") {
		t.Fatalf("custom actions missing: %v", tt.Texts())
	}
	tt.Key(0, ui.KeyDown)
	tt.Key(0, ui.KeyEnter)
	tt.Frame()
	if ran != "a2" {
		t.Errorf("ran %q, want a2", ran)
	}
}

func TestPaletteIniHelpers(t *testing.T) {
	text := " [Favorites] \n10=Calculator\nnope=Ignored\n0=Ignored\n2=Visual Studio Code\n1=Terminal\n; comment\n\n[Hotkeys]\nCtrl+Alt+T=Windows Terminal\nCtrl+Alt+C=nanocast:clipboard\nbad line\n"
	favs := paletteParseFavorites(text)
	if got := strings.Join(favs, "|"); got != "Terminal|Visual Studio Code|Calculator" {
		t.Errorf("favorites = %q", got)
	}
	targets, keys := paletteParseHotkeys(text)
	if got := strings.Join(targets, "|"); got != "Windows Terminal|nanocast:clipboard" {
		t.Errorf("hotkey targets = %q", got)
	}
	if got := strings.Join(keys, "|"); got != "Ctrl+Alt+T|Ctrl+Alt+C" {
		t.Errorf("hotkey keys = %q", got)
	}

	dir := t.TempDir()
	path := filepath.Join(dir, "settings.ini")
	original := "; keep me\r\n[General]\r\nhotkey=Alt+Space\r\n\r\n[Favorites]\r\n; comment inside\r\n2=Calculator\r\n"
	if err := os.WriteFile(path, []byte(original), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := paletteWriteFavorite(path, "Visual Studio Code", "vsc", true); err != nil {
		t.Fatal(err)
	}
	got := paletteReadFile(path)
	if !strings.Contains(got, "; keep me") || !strings.Contains(got, "hotkey=Alt+Space") || !strings.Contains(got, "; comment inside") {
		t.Errorf("write lost comments/sections:\n%s", got)
	}
	if !strings.Contains(got, "3=Visual Studio Code") || !strings.Contains(got, "\r\n") {
		t.Errorf("favorite line missing or line endings changed:\n%q", got)
	}
	if favs := paletteParseFavorites(got); strings.Join(favs, "|") != "Calculator|Visual Studio Code" {
		t.Errorf("favorites after add = %v", favs)
	}
	if err := paletteWriteFavorite(path, "Calculator", "", false); err != nil {
		t.Fatal(err)
	}
	if favs := paletteParseFavorites(paletteReadFile(path)); strings.Join(favs, "|") != "Visual Studio Code" {
		t.Errorf("favorites after remove = %v", favs)
	}
	// Writing to a missing file creates the section.
	fresh := filepath.Join(dir, "fresh.ini")
	if err := paletteWriteFavorite(fresh, "Calculator", "", true); err != nil {
		t.Fatal(err)
	}
	if favs := paletteParseFavorites(paletteReadFile(fresh)); len(favs) != 1 || favs[0] != "Calculator" {
		t.Errorf("fresh favorites = %v", favs)
	}
}

func TestCalcAnswerGroupingAndAction(t *testing.T) {
	l := testLauncher(t)
	l.hide = func() {}
	copied := ""
	l.copyText = func(s string) { copied = s }
	l.query.Set("2^10")
	var calc result
	for _, r := range l.filterResults() {
		if r.kind == kindCalc {
			calc = r
			break
		}
	}
	if calc.calcVal != "1024" || calc.calcDisplay != "1,024" || !strings.Contains(calc.title, "1,024") {
		t.Fatalf("calc row = %+v", calc)
	}
	acts := l.actionsFor(calc)
	if len(acts) != 2 || acts[0].label != "Copy Answer" || acts[1].label != "Copy with grouping" {
		t.Fatalf("calc actions = %v", actionLabels(acts))
	}
	if err := acts[1].run(); err != nil {
		t.Fatal(err)
	}
	if copied != "1,024" {
		t.Errorf("Copy with grouping copied %q", copied)
	}
	l.openResult(calc)
	if copied != "1024" {
		t.Errorf("Enter copied %q, want ungrouped 1024", copied)
	}
}
