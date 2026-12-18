package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func paletteWriteSettings(t *testing.T, dir, content string) {
	t.Helper()
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte(content), 0o644); err != nil {
		t.Fatal(err)
	}
}

func TestHomeScreenSections(t *testing.T) {
	dir := t.TempDir()
	paletteWriteSettings(t, dir, "[Favorites]\n1=Visual Studio Code\n2=nanocast:clipboard\n\n[Hotkeys]\nCtrl+Alt+T=Visual Studio Code\nCtrl+Alt+C=nanocast:clipboard\n")
	l := newLauncherWith(dir)
	l.now = func() float64 { return 1700000000 }
	l.iconOf = func(mygo.InstalledApp) *ui.Bitmap { return nil }

	l.apps.Set(installed())
	l.table = Table{}
	VisitOpen(l.table, "app:/Calculator", "", l.now()-10)
	VisitOpen(l.table, "app:/Calendar", "", l.now()-20)
	VisitOpen(l.table, "nanocast:files", "", l.now()-30)

	l.query.Set("")
	rs := l.filterResults()
	type row struct{ title, section string }
	var got []row
	for _, r := range rs {
		got = append(got, row{r.title, r.section})
	}
	want := []row{
		{"Visual Studio Code", "Favorites"},
		{"Clipboard History", ""},
		{"Calculator", "Recent"},
		{"Calendar", ""},
		{"Search Files", ""},
		{"Switch Windows", "Suggestions"}, // Quick AI is skipped: AI is off
		{"Search Emoji", ""},
		{"NanoCast Settings", ""},
	}
	if len(got) != len(want) {
		t.Fatalf("home rows = %v\nwant %v", got, want)
	}
	if testing.Verbose() {
		t.Logf("home rows = %v", got)
	}
	for i := range want {
		if got[i] != want[i] {
			t.Errorf("home row %d = %+v, want %+v", i, got[i], want[i])
		}
	}

	// Only the first row of each section carries the label.
	if got[1].section != "" || got[3].section != "" || got[6].section != "" {
		t.Errorf("section labels repeated: %v", got)
	}
	// A favorite and a suggestion that resolve to the same row appear once.
	seen := map[string]bool{}
	for _, r := range rs {
		if seen[r.key] {
			t.Errorf("duplicate home row %q", r.title)
		}
		seen[r.key] = true
	}
}

// With no favorites or history, home is just the C++ starting suggestions.
func TestHomeScreenWithoutHistory(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.query.Set("")
	rs := l.filterResults()
	if len(rs) == 0 || len(rs) > homeSuggestionLimit || rs[0].section != "Suggestions" {
		t.Fatalf("home without history = %v", titleList(rs))
	}
}

func TestRowHotkeyKeycaps(t *testing.T) {
	dir := t.TempDir()
	paletteWriteSettings(t, dir, "[Hotkeys]\nCtrl+Alt+F9=Visual Studio Code\nCtrl+Shift+F8=command:quit\nCtrl+Alt+C=nanocast:clipboard\n")
	l := newLauncherWith(dir)
	l.now = func() float64 { return 1700000000 }
	l.iconOf = func(mygo.InstalledApp) *ui.Bitmap { return nil }
	l.apps.Set(installed())

	l.query.Set("vsc")
	rs := l.filterResults()
	if len(rs) == 0 || l.rowHotkey(rs[0]) != "Ctrl+Alt+F9" {
		t.Errorf("vsc hotkey = %q", l.rowHotkey(rs[0]))
	}
	if got := paletteSplitKeys(l.rowHotkey(rs[0])); strings.Join(got, "|") != "Ctrl|Alt|F9" {
		t.Errorf("split hotkey = %v", got)
	}
	cmd := l.commandByID("command:quit")
	if cmd == nil {
		t.Fatal("missing quit command")
	}
	if l.rowHotkey(cmd.res) != "Ctrl+Shift+F8" {
		t.Errorf("command hotkey = %q", l.rowHotkey(cmd.res))
	}

	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	if !tt.HasText("F9") {
		t.Errorf("hotkey keycap missing from row, texts %q", tt.Texts())
	}

	// A command row shows its own keycaps too.
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Key(0, ui.KeyEscape)
	tt.Type("quit")
	tt.Frame()
	if !tt.HasText("F8") {
		t.Errorf("command keycap missing from row, texts %q", tt.Texts())
	}
}

func TestCalculatorCardAndEmptyStates(t *testing.T) {
	l := testLauncher(t)
	l.hide = func() {}
	copied := ""
	l.copyText = func(s string) { copied = s }
	tt := ui.NewTester(l.view, width, height)
	l.loading.Set(true)
	tt.Frame()
	if !tt.HasText("Finding apps…") || !tt.HasText("Looking for installed apps") {
		t.Errorf("loading state texts %q", tt.Texts())
	}
	l.apps.Set(installed())
	l.loading.Set(false)
	tt.Frame()
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Type("2+2")
	tt.Frame()
	for _, want := range []string{"Expression", "Answer", "2+2", "4", "Copy Answer"} {
		if !tt.HasText(want) {
			t.Errorf("calc card missing %q, texts %q", want, tt.Texts())
		}
	}
	exp, ok := tt.Find("Expression")
	answ, ok2 := tt.Find("Answer")
	if !ok || !ok2 || exp.X >= answ.X {
		t.Errorf("calc card panels not side by side: expression %v (%v), answer %v (%v)", exp, ok, answ, ok2)
	}
	tt.Key(0, ui.KeyEnter)
	if copied != "4" {
		t.Errorf("calc Enter copied %q", copied)
	}
	// The root always offers "Use … with" fallbacks; a screen with nothing
	// to show for the query gets the empty state.
	tt.Key(0, ui.KeyEscape)
	l.push(&screen{title: "Empty", items: func(string) []result { return nil }})
	tt.Type("zzzzzz")
	tt.Frame()
	if !tt.HasText("No results") || !tt.HasText("Try a different search") {
		t.Errorf("no-results state texts %q", tt.Texts())
	}
}

func TestHomeRecentResolvesCppRankingKeys(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.table = Table{}
	now := l.now()
	VisitOpen(l.table, "Visual Studio Code", "", now-10)
	VisitOpen(l.table, "Search Emoji", "", now-20)
	VisitOpen(l.table, "nanocast:settings", "", now-30)
	l.query.Set("")
	rs := l.filterResults()
	if len(rs) < 3 {
		t.Fatalf("home rows = %v", titleList(rs))
	}
	want := []string{"Visual Studio Code", "Search Emoji", "NanoCast Settings"}
	if rs[0].section != "Recent" {
		t.Errorf("first recent section = %q", rs[0].section)
	}
	for i, title := range want {
		if rs[i].title != title {
			t.Errorf("home row %d = %q, want %q (all %v)", i, rs[i].title, title, titleList(rs))
		}
		if i > 0 && rs[i].section != "" {
			t.Errorf("home row %d repeated section %q", i, rs[i].section)
		}
	}
}

func TestRowHotkeyIgnoresInvalidBindingsAndMatchesLikeCpp(t *testing.T) {
	dir := t.TempDir()
	paletteWriteSettings(t, dir, "[Hotkeys]\nHyper+Space=Visual Studio Code\nCtrl+Alt+F9=Visual Studio Code\nCtrl+Shift+F8=Quit NanoCast\nCtrl+Alt+C=nanocast:clipboard\n")
	l := newLauncherWith(dir)
	l.now = func() float64 { return 1700000000 }
	l.iconOf = func(mygo.InstalledApp) *ui.Bitmap { return nil }
	l.apps.Set(installed())
	if got := l.rowHotkey(result{kind: kindApp, app: mygo.InstalledApp{Name: "Visual Studio Code", ID: "vsc", Path: "/vsc"}}); got != "Ctrl+Alt+F9" {
		t.Errorf("app row hotkey = %q, want valid binding only", got)
	}
	// C++ binds commands by ID, not display name.
	if got := l.rowHotkey(result{kind: kindCommand, key: "command:quit", title: "Quit NanoCast"}); got != "" {
		t.Errorf("command-title binding showed keycap %q", got)
	}
	if got := l.rowHotkey(result{kind: kindCommand, key: "command:other", title: "Other"}); got != "" {
		t.Errorf("unrelated command row got keycap %q", got)
	}
}

func TestPalettePageUpPageDownMoveSelection(t *testing.T) {
	l := testLauncher(t)
	keepCommandsWithoutSuggestions(l)
	l.apps.Set(installed())
	tt := ui.NewTester(l.view, width, height)
	t.Cleanup(tt.Close)
	tt.Frame()
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	rs := l.results.Peek()
	if len(rs) < 10 {
		t.Fatalf("need 10+ rows, got %d", len(rs))
	}
	tt.Key(0, ui.KeyPageDown)
	if got := l.chosen.Peek(); got != rs[9].key {
		t.Fatalf("PageDown chose %q, want %q", got, rs[9].key)
	}
	tt.Key(0, ui.KeyPageUp)
	if got := l.chosen.Peek(); got != rs[0].key {
		t.Fatalf("PageUp chose %q, want %q", got, rs[0].key)
	}
}

func TestPaletteQueryInputLimitedTo255(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	tt := ui.NewTester(l.view, width, height)
	t.Cleanup(tt.Close)
	tt.Frame()
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Type(strings.Repeat("a", 300))
	if got := len([]rune(l.query.Peek())); got != 255 {
		t.Fatalf("query length = %d, want 255", got)
	}
}
