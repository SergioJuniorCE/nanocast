package main

import (
	"path/filepath"
	"runtime"
	"strings"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func requireWindowsDPAPI(t *testing.T) {
	t.Helper()
	if runtime.GOOS != "windows" {
		t.Skip("DPAPI clipboard persistence is Windows-only")
	}
}

var testApps = []string{"Calendar", "Visual Studio Code", "Activity Monitor", "Code Editor", "Xcode", "Calculator"}

func installed() []mygo.InstalledApp {
	var apps []mygo.InstalledApp
	for _, name := range testApps {
		apps = append(apps, mygo.InstalledApp{Name: name, ID: name, Path: "/" + name})
	}
	return apps
}

func titleList(rs []result) []string {
	var out []string
	for _, r := range rs {
		out = append(out, r.title)
	}
	return out
}

func testLauncher(t *testing.T) *launcher {
	t.Helper()
	l := newLauncherWith(t.TempDir())
	l.now = func() float64 { return 1700000000 }
	l.iconOf = func(mygo.InstalledApp) *ui.Bitmap { return nil }
	return l
}

// keepCommandsWithoutSuggestions drops commands that would fill the home
// screen's Suggestions section, so tests exercising the empty-query fallback
// (all apps and commands) stay deterministic when feature files are merged.
func keepCommandsWithoutSuggestions(l *launcher) {
	var kept []command
	for _, cmd := range l.commands {
		suggestion := false
		for _, s := range paletteSuggestions {
			if paletteIDMatches(cmd.id, s.id) || strings.EqualFold(cmd.title, s.title) {
				suggestion = true
				break
			}
		}
		if !suggestion {
			kept = append(kept, cmd)
		}
	}
	l.commands = kept
	l.baseResults = nil
	l.appIndexSrc = nil
	l.appEntries = nil
}

func TestFilter(t *testing.T) {
	l := testLauncher(t)
	keepCommandsWithoutSuggestions(l)
	l.apps.Set(installed())

	got := func(q string) []string {
		l.query.Set(q)
		return titleList(l.filterResults())
	}
	if got := got(""); len(got) != len(testApps)+len(l.commands) {
		t.Errorf("empty query returned %d results: %v", len(got), got)
	}
	if got := got("calculator"); len(got) == 0 || got[0] != "Calculator" {
		t.Errorf("calculator query = %v", got)
	}
	if got := got("vsc"); len(got) == 0 || got[0] != "Visual Studio Code" {
		t.Errorf("vsc query = %v", got)
	}
	// Nothing matches "zzz": only the "Use … with" fallback rows remain.
	l.query.Set("zzz")
	for _, r := range l.filterResults() {
		if !strings.HasPrefix(r.key, "fallback:") {
			t.Errorf("zzz query returned %q", r.title)
		}
	}
	if got := got("2+2"); len(got) == 0 || got[0] != "2+2 = 4" {
		t.Errorf("calc query = %v", got)
	}
	// Query separators match camel-humped names and are skipped when absent.
	if got := got("vs code"); len(got) == 0 || got[0] != "Visual Studio Code" {
		t.Errorf("vs code query = %v", got)
	}

	// Section labels ride on the first row of each section (no standalone
	// header rows that scroll under a sticky bar).
	l.query.Set("")
	rs := l.filterResults()
	if rs[0].section != "Applications" || rs[0].title != "Activity Monitor" {
		t.Errorf("first app row = %+v", rs[0])
	}
	for _, r := range rs[1:] {
		if r.section == "Applications" {
			t.Errorf("second app row %q repeated the section label", r.title)
		}
	}
	cmdStart := -1
	for i, r := range rs {
		if r.section != "Commands" {
			continue
		}
		if cmdStart >= 0 {
			t.Errorf("row %q repeated the Commands label", r.title)
		}
		cmdStart = i
	}
	if cmdStart < 0 || cmdStart != len(rs)-len(l.commands) {
		t.Errorf("first command row = %d, want %d (results %v)", cmdStart, len(rs)-len(l.commands), titleList(rs))
	}
	l.query.Set("2+2")
	if rs := l.filterResults(); len(rs) == 0 || rs[0].section != "Calculator" {
		t.Errorf("calc row = %+v", rs)
	}
}

// The palette opens while apps are still loading: it shows the loading state
// instead of commands alone, then selects and scrolls to the first app.
func TestOpensAtTopAfterAppsLoad(t *testing.T) {
	l := testLauncher(t)
	keepCommandsWithoutSuggestions(l)
	l.loading.Set(true)
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	if !tt.HasText("Finding apps…") {
		t.Fatalf("loading state missing, texts %q", tt.Texts())
	}
	if l.chosen.Peek() != "" {
		t.Errorf("chose %q while loading", l.chosen.Peek())
	}
	l.apps.Set(installed())
	l.loading.Set(false)
	tt.Frame()
	if l.chosen.Peek() != "app:/Activity Monitor" {
		t.Errorf("chosen after apps load = %q, want first app", l.chosen.Peek())
	}
	if !tt.HasText("Open Application") {
		t.Errorf("footer action label did not follow the chosen row, texts %q", tt.Texts())
	}
	if first, _ := l.list.Visible(); first != 0 {
		t.Errorf("list stayed scrolled at row %d after apps loaded", first)
	}

	// With more apps than fit, the list still starts at the top: no leftover
	// scroll from the loading state and no sticky header clipping rows.
	var many []mygo.InstalledApp
	for i := 0; i < 60; i++ {
		name := "App " + string(rune('A'+i%26)) + " " + string(rune('0'+i/26))
		many = append(many, mygo.InstalledApp{Name: name, ID: name, Path: "/" + name})
	}
	many = append(many, mygo.InstalledApp{Name: "WSL Settings", ID: "wsl", Path: "/wsl"})
	l2 := testLauncher(t)
	keepCommandsWithoutSuggestions(l2)
	l2.loading.Set(true)
	tt2 := ui.NewTester(l2.view, width, height)
	tt2.Frame()
	l2.apps.Set(many)
	l2.loading.Set(false)
	tt2.Frame()
	if first, _ := l2.list.Visible(); first != 0 {
		t.Errorf("long app list starts at row %d, want 0", first)
	}
	if got := l2.chosen.Peek(); got != firstSelectable(l2.results.Peek()) {
		t.Errorf("long app list chose %q, want first result %q", got, firstSelectable(l2.results.Peek()))
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
	if u := tt2.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
}

// Typing filters, the arrows choose from the search field, Enter opens the
// chosen app and hides the panel; Escape clears the query, then hides.
func TestPanel(t *testing.T) {
	l := testLauncher(t)
	keepCommandsWithoutSuggestions(l)
	var launched []string
	hidden, copied, quits := 0, "", 0
	l.launch = func(a mygo.InstalledApp) error {
		launched = append(launched, a.Name)
		return nil
	}
	l.hide = func() { hidden++ }
	l.copyText = func(s string) { copied = s }
	l.quit = func() { quits++ }

	tt := ui.NewTester(l.view, width, height)
	l.apps.Set(installed())
	tt.Frame()
	if !tt.HasText("Calendar") { // commands may sit below the fold as features add them
		t.Fatalf("texts %q", tt.Texts())
	}
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}

	// The footer action label follows the chosen row reactively.
	if !tt.HasText("Open Application") {
		t.Errorf("footer did not show Open Application after typing vsc, texts %q", tt.Texts())
	}
	tt.Type("vsc")
	if l.chosen.Peek() != "app:/Visual Studio Code" {
		t.Fatalf("vsc chose %q, results %v", l.chosen.Peek(), titleList(l.results.Peek()))
	}
	tt.Key(0, ui.KeyEnter)
	if len(launched) != 1 || launched[0] != "Visual Studio Code" || hidden != 1 {
		t.Errorf("Enter launched %v, hid %d", launched, hidden)
	}

	// The open was recorded with the folded query as a term.
	loaded := LoadRanking(filepath.Join(l.configDir, "launcher-ranking.tsv"), l.now())
	if v := loaded["app:/Visual Studio Code"]; v == nil || len(v.Terms) != 1 || v.Terms[0] != "vsc" {
		t.Errorf("ranking after open = %+v", v)
	}

	// Escape clears the query without hiding; a second Escape hides.
	tt.Key(0, ui.KeyEscape)
	if l.query.Peek() != "" || hidden != 1 {
		t.Errorf("Escape left %q, hid %d", l.query.Peek(), hidden)
	}
	tt.Key(0, ui.KeyEscape)
	if hidden != 2 {
		t.Errorf("Escape with no query hid %d times", hidden)
	}

	// Arrow keys move over selectable rows, skipping headers.
	tt.Type("cal")
	first := l.chosen.Peek()
	tt.Key(0, ui.KeyDown)
	second := l.chosen.Peek()
	if first == second || second == "" {
		t.Errorf("Down did not move the choice: %q -> %q (results %v)", first, second, titleList(l.results.Peek()))
	}
	tt.Key(0, ui.KeyUp)
	if l.chosen.Peek() != first {
		t.Errorf("Up did not return to %q, got %q", first, l.chosen.Peek())
	}

	// Opening the second app records a visit, so the next "cal" search ranks
	// that app first.
	var secondName string
	for _, r := range l.results.Peek() {
		if r.key == second {
			secondName = r.title
		}
	}
	tt.Key(0, ui.KeyDown)
	tt.Key(0, ui.KeyEnter)
	if len(launched) != 2 || launched[1] != secondName || hidden != 3 {
		t.Errorf("second Enter launched %v, hid %d", launched, hidden)
	}
	tt.Key(0, ui.KeyEscape) // clear "cal"
	tt.Type("cal")
	if l.chosen.Peek() != second {
		t.Errorf("frecency did not put %q first, chose %q", second, l.chosen.Peek())
	}

	// Calculator: Enter copies the result and hides the panel.
	tt.Key(0, ui.KeyEscape) // clear "cal"
	tt.Type("2+2")
	if !tt.HasText("2+2 = 4") {
		t.Fatalf("calc row missing, texts %q", tt.Texts())
	}
	tt.Key(0, ui.KeyEnter)
	if copied != "4" || hidden != 4 {
		t.Errorf("calc Enter copied %q, hid %d", copied, hidden)
	}

	// Commands run through the same path.
	tt.Key(0, ui.KeyEscape) // clear "2+2"
	tt.Type("quit")
	if !tt.HasText("Run Command") {
		t.Errorf("footer did not show Run Command for a command query, texts %q", tt.Texts())
	}
	tt.Key(0, ui.KeyEnter)
	if quits != 1 || hidden != 5 {
		t.Errorf("quit command ran %d times, hid %d", quits, hidden)
	}

	// No match leaves only the "Use … with" fallbacks.
	tt.Key(0, ui.KeyEscape)
	tt.Type("zzzzzz")
	if !tt.HasText(`Use "zzzzzz" with...`) || tt.HasText("Visual Studio Code") {
		t.Errorf("fallbacks missing, texts %q", tt.Texts())
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
}
