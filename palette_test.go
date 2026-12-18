package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func writeSettings(t *testing.T, dir, content string) {
	t.Helper()
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte(content), 0o644); err != nil {
		t.Fatal(err)
	}
}

func TestHomeScreenSections(t *testing.T) {
	dir := t.TempDir()
	writeSettings(t, dir, "[Favorites]\n1=Visual Studio Code\n2=nanocast:clipboard\n\n[Hotkeys]\nCtrl+Alt+T=Visual Studio Code\nCtrl+Alt+C=nanocast:clipboard\n")
	l := newLauncherWith(dir)
	l.now = func() float64 { return 1700000000 }
	l.iconOf = func(mygo.InstalledApp) *ui.Bitmap { return nil }

	// Pretend the parallel feature agents registered these commands.
	for _, spec := range []struct{ id, title string }{
		{"feature:clipboard", "Clipboard History"},
		{"feature:files", "Search Files"},
		{"feature:window", "Switch Windows"},
		{"feature:quick-ai", "Quick AI"},
		{"feature:emoji", "Search Emoji"},
		{"feature:settings", "NanoCast Settings"},
	} {
		l.commands = append(l.commands, command{id: spec.id, title: spec.title,
			res: result{key: spec.id, kind: kindCommand, title: spec.title, right: "Command"}})
	}
	l.apps.Set(installed())
	l.table = Table{}
	VisitOpen(l.table, "app:/Calculator", "", l.now()-10)
	VisitOpen(l.table, "app:/Calendar", "", l.now()-20)
	VisitOpen(l.table, "feature:files", "", l.now()-30)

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
		{"Switch Windows", "Suggestions"},
		{"Quick AI", ""},
		{"Search Emoji", ""},
		{"NanoCast Settings", ""},
	}
	if len(got) != len(want) {
		t.Fatalf("home rows = %v\nwant %v", got, want)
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

func TestHomeScreenFallbackWithoutItems(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.query.Set("")
	rs := l.filterResults()
	if len(rs) != len(testApps)+len(l.commands) {
		t.Fatalf("fallback empty query returned %d rows, want %d", len(rs), len(testApps)+len(l.commands))
	}
	if rs[0].section != "Applications" || rs[0].title != "Activity Monitor" {
		t.Errorf("fallback first row = %+v", rs[0])
	}
}

func TestRowHotkeyKeycaps(t *testing.T) {
	dir := t.TempDir()
	writeSettings(t, dir, "[Hotkeys]\nCtrl+Alt+F9=Visual Studio Code\nCtrl+Shift+F8=command:quit\nCtrl+Alt+C=nanocast:clipboard\n")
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
	tt.Key(0, ui.KeyEscape)
	tt.Type("zzzzzz")
	tt.Frame()
	if !tt.HasText("No results") || !tt.HasText("Try a different search") {
		t.Errorf("no-results state texts %q", tt.Texts())
	}
}
