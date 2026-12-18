package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/SergioJuniorCE/nanocast/internal/ext"
	"github.com/egoist/mygo/apptest"
	"github.com/egoist/mygo/ui"
)

func fixtureCommand(t *testing.T, fixture, command string) ext.Command {
	t.Helper()
	manifest, ok := ext.LoadManifest(filepath.Join("testdata", fixture))
	if !ok {
		t.Fatalf("load manifest %s", fixture)
	}
	for _, c := range manifest.Commands {
		if c.CommandName == command {
			return c
		}
	}
	t.Fatalf("fixture %s has no command %s", fixture, command)
	return ext.Command{}
}

func waitExtUI(t *testing.T, tt *ui.Tester, cond func() bool) {
	t.Helper()
	deadline := time.Now().Add(8 * time.Second)
	for {
		tt.Frame()
		if cond() {
			return
		}
		if time.Now().After(deadline) {
			t.Fatalf("timed out waiting for extension UI; texts=%q", tt.Texts())
		}
		time.Sleep(10 * time.Millisecond)
	}
}

func TestExtensionCommandsSettingGate(t *testing.T) {
	dir := t.TempDir()
	extRoot := filepath.Join(dir, "extensions", "raycast-hello")
	for _, rel := range []string{"package.json", "dist/hello.js", "dist/search.js", "dist/run.js"} {
		data, err := os.ReadFile(filepath.Join("testdata", "raycast-hello", filepath.FromSlash(rel)))
		if err != nil {
			t.Fatal(err)
		}
		dst := filepath.Join(extRoot, filepath.FromSlash(rel))
		if err := os.MkdirAll(filepath.Dir(dst), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(dst, data, 0o644); err != nil {
			t.Fatal(err)
		}
	}
	if err := writeFileText(filepath.Join(dir, "settings.ini"), "[Extensions]\nenabled=0\n"); err != nil {
		t.Fatal(err)
	}
	l := newLauncherWith(dir)
	ids := map[string]bool{}
	for _, c := range l.commands {
		ids[c.id] = true
	}
	if ids["nanocast:ext/fixture-ext/hello"] {
		t.Fatal("extension commands registered while disabled")
	}
	if err := writeFileText(filepath.Join(dir, "settings.ini"), "[Extensions]\nenabled=1\n"); err != nil {
		t.Fatal(err)
	}
	l = newLauncherWith(dir)
	found := map[string]command{}
	for _, c := range l.commands {
		found[c.id] = c
	}
	hello, ok := found["nanocast:ext/fixture-ext/hello"]
	if !ok {
		t.Fatalf("extension command missing; commands=%v", titleList(l.commandsResults()))
	}
	if hello.title != "Fixture Hello" || !hello.keepOpen {
		t.Errorf("hello command = %+v", hello)
	}
	if run, ok := found["nanocast:ext/fixture-ext/run"]; !ok || run.keepOpen {
		t.Errorf("run command = %+v ok=%v", run, ok)
	}
	if !strings.Contains(found["nanocast:ext/fixture-ext/hello"].keywords, "fixture") {
		t.Errorf("keywords = %q", found["nanocast:ext/fixture-ext/hello"].keywords)
	}
}

func (l *launcher) commandsResults() []result {
	var out []result
	for _, c := range l.commands {
		out = append(out, c.res)
	}
	return out
}

func TestExtensionListActionPanelAndClipboard(t *testing.T) {
	apptest.Reset()
	l := testLauncher(t)
	l.apps.Set(installed())
	var copied string
	hidden := 0
	l.copyText = func(s string) { copied = s }
	l.hide = func() { hidden++ }
	cmd := fixtureCommand(t, "raycast-hello", "hello")
	if err := l.startExtensionCommand(cmd); err != nil {
		t.Fatal(err)
	}
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	waitExtUI(t, tt, func() bool { return tt.HasText("Hello! 0") })

	for _, want := range []string{"Greetings", "Hello! 0", "hello@fixture-ext", "Second item", "Subtitle", "Copy Greeting"} {
		if !tt.HasText(want) {
			t.Errorf("missing text %q in %q", want, tt.Texts())
		}
	}
	if got := l.chosen.Peek(); got != "1" {
		t.Errorf("chosen = %q, want 1", got)
	}
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Key(0, ui.KeyDown)
	if got := l.chosen.Peek(); got != "2" {
		t.Errorf("chosen after down = %q, want 2", got)
	}
	tt.Key(0, ui.KeyUp)
	if got := l.chosen.Peek(); got != "1" {
		t.Errorf("chosen after up = %q, want 1", got)
	}
	// Ctrl+K opens the row's ActionPanel; Down picks Increment, Enter runs it.
	tt.Key(ui.Cmd, ui.KeyK)
	tt.Frame()
	if !tt.HasText("Copy Greeting") || !tt.HasText("Increment") {
		t.Fatalf("action menu missing; texts=%q", tt.Texts())
	}
	tt.Key(0, ui.KeyDown)
	tt.Key(0, ui.KeyEnter)
	waitExtUI(t, tt, func() bool { return tt.HasText("Hello! 1") })
	// Enter on the selected row runs its primary action: Copy Greeting -> clipboard + close.
	tt.Key(0, ui.KeyEnter)
	waitExtUI(t, tt, func() bool { return copied == "Hello!" && hidden > 0 })
	if copied != "Hello!" || hidden == 0 {
		t.Errorf("copied=%q hidden=%d", copied, hidden)
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
	tt.Close()
	l.popAll()
}

func TestExtensionSearchableList(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	cmd := fixtureCommand(t, "raycast-hello", "search")
	if err := l.startExtensionCommand(cmd); err != nil {
		t.Fatal(err)
	}
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	waitExtUI(t, tt, func() bool { return tt.HasText("alpha") && tt.HasText("gamma") })
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Type("be")
	waitExtUI(t, tt, func() bool { return tt.HasText("beta") && !tt.HasText("alpha") })
	if !tt.HasText("beta") || tt.HasText("alpha") {
		t.Errorf("search texts = %q", tt.Texts())
	}
	tt.Close()
	l.popAll()
}

func TestExtensionDetailMarkdownAndAction(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	var copied string
	hidden := 0
	l.copyText = func(s string) { copied = s }
	l.hide = func() { hidden++ }
	cmd := fixtureCommand(t, "raycast-api", "detail")
	if err := l.startExtensionCommand(cmd); err != nil {
		t.Fatal(err)
	}
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	waitExtUI(t, tt, func() bool { return tt.HasText("Details") && tt.HasText("let x = 1;") })
	for _, want := range []string{"Details", "Field", "Value", "Site", "Example", "Title", "• item one", "let x = 1;", "Copy"} {
		if !tt.HasText(want) {
			t.Errorf("missing detail text %q in %q", want, tt.Texts())
		}
	}
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Key(ui.Cmd, ui.KeyK)
	tt.Frame()
	if !tt.HasText("Copy") {
		t.Fatalf("action menu missing Copy; texts=%q", tt.Texts())
	}
	tt.Key(0, ui.KeyEnter)
	waitExtUI(t, tt, func() bool { return copied == "detail-copy" && hidden > 0 })
	if copied != "detail-copy" {
		t.Errorf("copied = %q", copied)
	}
	tt.Close()
	l.popAll()
}

func TestExtensionFormCtrlEnterSubmit(t *testing.T) {
	apptest.Reset()
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	cmd := fixtureCommand(t, "raycast-api", "form")
	if err := l.startExtensionCommand(cmd); err != nil {
		t.Fatal(err)
	}
	run := currentExtRun(l)
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	waitExtUI(t, tt, func() bool {
		return run.session.View.Kind == ext.ViewForm && len(run.session.View.Fields) == 4 && run.session.Status() == ""
	})
	// The first field is focused automatically; typing sends its onChange action.
	tt.Type("X")
	waitExtUI(t, tt, func() bool { return run.session.View.Fields[0].Value == "startX" })
	// Focus the TextArea, type there, then Ctrl+Enter submits the form.
	run.ui.fieldFocus[1]()
	tt.Frame()
	tt.Type("line one")
	waitExtUI(t, tt, func() bool { return run.session.View.Fields[1].Value == "line one" })
	tt.Key(ui.Cmd, ui.KeyEnter)
	waitExtUI(t, tt, func() bool {
		for _, n := range apptest.Notifications() {
			if n.Title == "Saved" {
				return true
			}
		}
		return false
	})
	found := false
	for _, n := range apptest.Notifications() {
		if n.Title == "Saved" {
			found = true
			if !strings.Contains(n.Body, `"name":"startX"`) || !strings.Contains(n.Body, `"bio":"line one"`) {
				t.Errorf("toast body = %q", n.Body)
			}
		}
	}
	if !found {
		t.Fatal("no Saved notification")
	}
	// Checkbox toggle via Enter on its row.
	tt.Close()
	run.close()
	l.popAll()
}

func TestExtensionFormCheckboxAndDropdown(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	cmd := fixtureCommand(t, "raycast-api", "form")
	if err := l.startExtensionCommand(cmd); err != nil {
		t.Fatal(err)
	}
	run := currentExtRun(l)
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	waitExtUI(t, tt, func() bool {
		return run.session.View.Kind == ext.ViewForm && len(run.ui.fieldFocus) == 4 && run.ui.fieldFocus[0] != nil
	})
	// Rows 2 and 3 are the checkbox and dropdown form fields.
	run.activateKey("2")
	waitExtUI(t, tt, func() bool { return run.session.View.Fields[2].Value == "true" })
	run.activateKey("3")
	waitExtUI(t, tt, func() bool { return run.session.View.Fields[3].Value == "blue" })
	tt.Close()
	run.close()
	l.popAll()
}

func TestExtensionGridArrowsAndAction(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	var copied string
	hidden := 0
	l.copyText = func(s string) { copied = s }
	l.hide = func() { hidden++ }
	cmd := fixtureCommand(t, "raycast-api", "grid")
	if err := l.startExtensionCommand(cmd); err != nil {
		t.Fatal(err)
	}
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	waitExtUI(t, tt, func() bool { return tt.HasText("First tile") && tt.HasText("Second tile") })
	for _, want := range []string{"Tiles", "First tile", "One", "Second tile"} {
		if !tt.HasText(want) {
			t.Errorf("missing grid text %q in %q", want, tt.Texts())
		}
	}
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Key(0, ui.KeyRight)
	if got := l.chosen.Peek(); got != "2" {
		t.Errorf("right chose %q, want 2", got)
	}
	tt.Key(0, ui.KeyLeft)
	if got := l.chosen.Peek(); got != "1" {
		t.Errorf("left chose %q, want 1", got)
	}
	tt.Key(0, ui.KeyDown)
	if got := l.chosen.Peek(); got != "2" {
		t.Errorf("down chose %q, want 2", got)
	}
	tt.Key(0, ui.KeyUp)
	// ActionPanel on the selected tile.
	tt.Key(ui.Cmd, ui.KeyK)
	tt.Frame()
	tt.Key(0, ui.KeyEnter)
	waitExtUI(t, tt, func() bool { return copied == "grid-copy" && hidden > 0 })
	if copied != "grid-copy" {
		t.Errorf("copied = %q", copied)
	}
	tt.Close()
	l.popAll()
}

func TestExtensionNavigation(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	cmd := fixtureCommand(t, "raycast-api", "nav")
	if err := l.startExtensionCommand(cmd); err != nil {
		t.Fatal(err)
	}
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	waitExtUI(t, tt, func() bool { return tt.HasText("Home") })
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	// Go pushes the second screen; Escape asks the helper to go back.
	tt.Key(0, ui.KeyEnter)
	waitExtUI(t, tt, func() bool { return tt.HasText("Second pushed") && tt.HasText("Pop via hook") })
	if !tt.HasText("Second pushed") {
		t.Fatalf("push failed: %q", tt.Texts())
	}
	tt.Key(0, ui.KeyDown)
	tt.Key(0, ui.KeyUp)
	tt.Key(0, ui.KeyEscape)
	waitExtUI(t, tt, func() bool { return tt.HasText("Home") && !tt.HasText("Second pushed") })
	// Push again, select "Pop via hook" and run its action (navigation.pop).
	tt.Key(0, ui.KeyEnter)
	waitExtUI(t, tt, func() bool { return tt.HasText("Pop via hook") })
	tt.Key(0, ui.KeyDown)
	tt.Key(0, ui.KeyEnter)
	waitExtUI(t, tt, func() bool { return tt.HasText("Home") && !tt.HasText("Pop via hook") })
	tt.Close()
	l.popAll()
}
