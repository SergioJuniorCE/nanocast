package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/egoist/mygo/ui"
)

func writeSettings(t *testing.T, dir, content string) {
	t.Helper()
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte(content), 0o600); err != nil {
		t.Fatal(err)
	}
}

func hasCommand(l *launcher, id string) bool {
	for _, c := range l.commands {
		if c.id == id {
			return true
		}
	}
	return false
}

func TestAIFeatureDisabledByDefault(t *testing.T) {
	l := testLauncher(t)
	for _, c := range l.commands {
		if strings.HasPrefix(c.id, "nanocast:quick-ai") || c.id == "nanocast:ai-chat" ||
			c.id == "nanocast:set-ai-api-key" || c.id == "nanocast:mcp" || c.id == "nanocast:fix-grammar" {
			t.Errorf("feature command %q should be off by default", c.id)
		}
	}
	l.query.Set("hello")
	for _, r := range l.filterResults() {
		if r.title == "Ask Quick AI" {
			t.Errorf("Ask Quick AI row should be off by default: %#v", r)
		}
	}
}

func TestAIFeatureCommandsAndRootRow(t *testing.T) {
	dir := t.TempDir()
	writeSettings(t, dir, "[AI]\nenabled=1\nprovider=openai-compatible\nmodel=\n")
	savedCfg := aiCurrentConfig()
	defer aiConfigure(savedCfg)
	defer func() { aiRT.mu.Lock(); aiRT.dir = ""; aiRT.mu.Unlock() }()
	l := newLauncherWith(dir)
	l.now = func() float64 { return 1700000000 }
	l.hide = func() {}
	l.copyText = func(string) {}
	for _, id := range []string{"nanocast:quick-ai", "nanocast:ai-chat", "nanocast:set-ai-api-key"} {
		if !hasCommand(l, id) {
			t.Errorf("missing AI command %q", id)
		}
	}
	l.apps.Set(installed())
	l.query.Set("hello")
	rs := l.filterResults()
	var ask *result
	for i := range rs {
		if rs[i].title == "Ask Quick AI" {
			ask = &rs[i]
			break
		}
	}
	if ask == nil {
		t.Fatalf("Ask Quick AI row missing: %v", titleList(rs))
	}
	if ask.section != `Use "hello" with...` || ask.right != "Quick AI" || !ask.keepOpen {
		t.Errorf("Ask Quick AI row = %#v", *ask)
	}
	if err := ask.run(); err != nil {
		t.Fatal(err)
	}
	sc := l.topScreen()
	if sc == nil || sc.title != "Ask AI…" {
		t.Fatalf("top screen = %#v", sc)
	}
	rows := l.screenResults(sc, "")
	if len(rows) != 1 || rows[0].title != "Thinking…" || rows[0].right != "Streaming" || rows[0].action != "Stop" {
		t.Errorf("streaming rows = %#v", rows)
	}
	// Stop the in-flight stream (the test config has no model) and leave the screen.
	rows[0].run()
	rows = l.screenResults(sc, "")
	if len(rows) != 1 || rows[0].right != "Error" {
		t.Errorf("stopped rows = %#v", rows)
	}
	l.pop()
}

func TestQuickAITabAndState(t *testing.T) {
	dir := t.TempDir()
	writeSettings(t, dir, "[AI]\nenabled=1\nmodel=\n")
	savedCfg := aiCurrentConfig()
	defer aiConfigure(savedCfg)
	quickAIReset()
	defer quickAIReset()
	l := newLauncherWith(dir)
	l.now = func() float64 { return 1700000000 }
	l.hide = func() {}
	l.copyText = func(string) {}
	l.apps.Set(installed())

	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	if !tt.HasText("Quick AI") || !tt.HasText("Tab") {
		t.Errorf("Quick AI Tab hint missing, texts %v", tt.Texts())
	}
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Type("hello")
	if !tt.HasText("Ask Quick AI") {
		t.Errorf("Ask Quick AI row missing, texts %v", tt.Texts())
	}
	tt.Key(0, ui.KeyTab)
	if sc := l.topScreen(); sc == nil || sc.title != "Ask AI…" {
		t.Fatalf("Tab did not open Quick AI: %#v", sc)
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
	l.pop()

	// Pure state machine: deltas, done, cancel and stopped.
	quickAIReset()
	quickAI.Streaming = true
	quickAI.Generation = 5
	quickAI.Question = "q"
	if quickAIOnDelta(4, "nope") || quickAI.Answer != "" {
		t.Error("stale delta accepted")
	}
	if !quickAIOnDelta(5, "Hel") || !quickAIOnDelta(5, "lo") || quickAI.Answer != "Hello" {
		t.Errorf("answer = %q", quickAI.Answer)
	}
	if !quickAIOnDone(5, "") || quickAI.Streaming || !quickAI.HasResult || quickAI.Error != "" {
		t.Errorf("after done: %#v", quickAI)
	}
	quickAIReset()
	quickAI.Streaming = true
	quickAI.Generation = 9
	quickAI.Question = "q"
	if !quickAIOnDone(9, aiCancelled) || quickAI.Error != "Stopped." || !quickAI.HasResult {
		t.Errorf("cancelled stop: %#v", quickAI)
	}
}
