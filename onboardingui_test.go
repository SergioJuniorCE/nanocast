package main

import (
	"image/png"
	"os"
	"path/filepath"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/apptest"
	"github.com/egoist/mygo/ui"
)

type fakeOnboardingDeps struct {
	hotkey     string
	notice     string
	taken      map[string]string
	login      bool
	loginCalls []bool
	imports    []string
	tries      int
	closed     int
	saveCalls  []string
}

func (f *fakeOnboardingDeps) ReadHotkey() string   { return f.hotkey }
func (f *fakeOnboardingDeps) HotkeyNotice() string { return f.notice }
func (f *fakeOnboardingDeps) OpenAtLogin() bool    { return f.login }
func (f *fakeOnboardingDeps) TryHotkey()           { f.tries++ }
func (f *fakeOnboardingDeps) Closed()              { f.closed++ }
func (f *fakeOnboardingDeps) SetOpenAtLogin(on bool) error {
	f.loginCalls = append(f.loginCalls, on)
	f.login = on
	return nil
}
func (f *fakeOnboardingDeps) SaveHotkey(text string) string {
	f.saveCalls = append(f.saveCalls, text)
	if text == "" {
		return "Not a hotkey NanoCast can read."
	}
	if msg, ok := f.taken[text]; ok {
		return msg
	}
	f.hotkey = text
	return ""
}
func (f *fakeOnboardingDeps) ImportRaycast(path string) error {
	f.imports = append(f.imports, path)
	return nil
}

func newOnboardingTester(t *testing.T, dir string, deps *fakeOnboardingDeps) (*onboarding, *ui.Tester) {
	t.Helper()
	st := newOnboarding(dir, deps)
	tt := ui.NewTester(st.view, onboardingWidth, onboardingHeight)
	t.Cleanup(tt.Close)
	return st, tt
}

func TestOnboardingWelcomeImportNavigation(t *testing.T) {
	dir := t.TempDir()
	deps := &fakeOnboardingDeps{hotkey: "Alt+Space"}
	_, tt := newOnboardingTester(t, dir, deps)

	if !tt.HasText("Welcome to NanoCast") || !tt.HasText("Everything on your PC, one keystroke away.") {
		t.Fatalf("welcome page texts = %q", tt.Texts())
	}
	for _, card := range onboardingFeatureCards {
		if !tt.HasText(card.name) || !tt.HasText(card.desc) {
			t.Errorf("feature card %q (%q) missing from texts %q", card.name, card.desc, tt.Texts())
		}
	}
	if _, ok := tt.Find("Back"); ok {
		t.Error("Back is shown on Welcome")
	}
	if _, ok := tt.Find("Skip"); ok {
		t.Error("Skip is shown on Welcome")
	}
	if !tt.HasText("Next") {
		t.Error("Next missing on Welcome")
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("untracked reads: %v", u)
	}

	if err := tt.Click("Next"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Import from Raycast") ||
		!tt.HasText("Bring your shortcuts, favorites and clipboard history along.") ||
		!tt.HasText("Optional — you can import later from the launcher.") {
		t.Errorf("import page texts = %q", tt.Texts())
	}
	if !tt.HasText("Import from Raycast...") ||
		!tt.HasText("The import flow opens beside this window and brings quicklinks, snippets,") {
		t.Errorf("import caption/button missing, texts = %q", tt.Texts())
	}
	if _, ok := tt.Find("Back"); !ok {
		t.Error("Back missing on Import")
	}
	if _, ok := tt.Find("Skip"); !ok {
		t.Error("Skip missing on Import")
	}
	if err := tt.Click("Import from Raycast..."); err != nil {
		t.Fatal(err)
	}
	if len(deps.imports) != 1 || deps.imports[0] != "" {
		t.Errorf("import calls = %q, want one prompt", deps.imports)
	}
	// The interface also carries an explicit file path.
	path := filepath.Join(dir, "export.rayconfig")
	st := newOnboarding(dir, deps)
	if err := st.runRaycastImport(path); err != nil {
		t.Fatal(err)
	}
	if len(deps.imports) != 2 || deps.imports[1] != path {
		t.Errorf("import path call = %q", deps.imports)
	}

	if err := tt.Click("Skip"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Set Up Your Launcher") || !tt.HasText("Get Started") {
		t.Errorf("shortcut page after Skip texts = %q", tt.Texts())
	}
	if _, ok := tt.Find("Skip"); ok {
		t.Error("Skip still shown on Shortcut")
	}
	if err := tt.Click("Back"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Import from Raycast") {
		t.Errorf("Back did not return to Import: %q", tt.Texts())
	}
	if err := tt.Click("Back"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Welcome to NanoCast") {
		t.Errorf("Back did not return to Welcome: %q", tt.Texts())
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("untracked reads: %v", u)
	}
}

func TestOnboardingShortcutCaptureConflictTryLoginAndFinish(t *testing.T) {
	dir := t.TempDir()
	if !onboardingBegin(dir) {
		t.Fatal("could not create pending marker")
	}
	deps := &fakeOnboardingDeps{
		hotkey: "Ctrl+Alt+Space",
		notice: "Alt+Space is taken, so NanoCast is using Ctrl+Alt+Space.",
		login:  true,
		taken:  map[string]string{"Ctrl+Shift+Space": "That hotkey is taken by another app."},
	}
	st, tt := newOnboardingTester(t, dir, deps)
	if err := tt.Click("Next"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Next"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Set Up Your Launcher") ||
		!tt.HasText("Choose the shortcut that opens NanoCast from anywhere.") {
		t.Fatalf("shortcut page texts = %q", tt.Texts())
	}
	if !tt.HasText("Ctrl+Alt+Space") {
		t.Errorf("current hotkey not shown: %q", tt.Texts())
	}
	if !tt.HasText("Alt+Space is taken, so NanoCast is using Ctrl+Alt+Space.") {
		t.Errorf("hotkey warning missing: %q", tt.Texts())
	}
	if !tt.HasText("Try it") || !tt.HasText("Launch at login") ||
		!tt.HasText("Open NanoCast in the background when you sign in.") {
		t.Errorf("shortcut page controls missing: %q", tt.Texts())
	}
	if !tt.Focused("Launcher shortcut") {
		t.Errorf("launcher shortcut field is not focused: %q", tt.Texts())
	}

	if err := tt.Click("Try it"); err != nil {
		t.Fatal(err)
	}
	if deps.tries != 1 {
		t.Errorf("Try it called %d times, want 1", deps.tries)
	}

	if !tt.Checked("Launch at login") {
		t.Error("login switch should start on")
	}
	if err := tt.Click("Launch at login"); err != nil {
		t.Fatal(err)
	}
	if deps.login || len(deps.loginCalls) != 1 || deps.loginCalls[0] {
		t.Errorf("login after click = %v calls %v", deps.login, deps.loginCalls)
	}
	if tt.Checked("Launch at login") {
		t.Error("login switch still checked after turning off")
	}
	if err := tt.Click("Launch at login"); err != nil {
		t.Fatal(err)
	}
	if !deps.login || len(deps.loginCalls) != 2 || !deps.loginCalls[1] {
		t.Errorf("login after second click = %v calls %v", deps.login, deps.loginCalls)
	}
	if !tt.Checked("Launch at login") {
		t.Error("login switch not checked after turning on")
	}

	// Capture a new shortcut.
	if err := tt.Click("Launcher shortcut"); err != nil {
		t.Fatal(err)
	}
	if !st.rec.Recording() {
		t.Fatalf("recorder did not start on click: focused=%q texts=%q", func() string {
			for _, name := range []string{"Launcher shortcut", "Try it", "Launch at login"} {
				if tt.Focused(name) {
					return name
				}
			}
			return ""
		}(), tt.Texts())
	}
	tt.Key(ui.Ctrl|ui.Alt, ui.KeyK)
	if deps.hotkey != "Ctrl+Alt+K" {
		t.Errorf("saved hotkey = %q, want Ctrl+Alt+K (calls %q)", deps.hotkey, deps.saveCalls)
	}
	if !tt.HasText("Ctrl+Alt+K") {
		t.Errorf("new hotkey not shown: %q", tt.Texts())
	}

	// A conflict stays inline and keeps the previous shortcut.
	if err := tt.Click("Launcher shortcut"); err != nil {
		t.Fatal(err)
	}
	tt.Key(ui.Ctrl|ui.Shift, ui.KeySpace)
	if !tt.HasText("That hotkey is taken by another app.") {
		t.Errorf("inline conflict missing: %q", tt.Texts())
	}
	if deps.hotkey != "Ctrl+Alt+K" {
		t.Errorf("conflicting hotkey overwrote %q", deps.hotkey)
	}
	// Recording continues after the refusal; a free shortcut is accepted.
	tt.Key(ui.Alt|ui.Shift, ui.KeySpace)
	if deps.hotkey != "Alt+Shift+Space" {
		t.Errorf("hotkey after retry = %q", deps.hotkey)
	}
	if !tt.HasText("Alt+Shift+Space") {
		t.Errorf("retry hotkey not shown: %q", tt.Texts())
	}

	if err := tt.Click("Get Started"); err != nil {
		t.Fatal(err)
	}
	if !onboardingHasOnboarded(dir) || onboardingIsPending(dir) {
		t.Errorf("finish: onboarded=%v pending=%v", onboardingHasOnboarded(dir), onboardingIsPending(dir))
	}
	if deps.closed != 1 {
		t.Errorf("closed hook called %d times, want 1", deps.closed)
	}
	// Finishing twice is a no-op.
	st.finish()
	if deps.closed != 1 {
		t.Errorf("second finish called closed hook: %d", deps.closed)
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("untracked reads: %v", u)
	}
}

func TestOnboardingEscapeFinishes(t *testing.T) {
	dir := t.TempDir()
	onboardingBegin(dir)
	deps := &fakeOnboardingDeps{hotkey: "Alt+Space"}
	_, tt := newOnboardingTester(t, dir, deps)
	tt.Key(0, ui.KeyEscape)
	if !onboardingHasOnboarded(dir) || onboardingIsPending(dir) {
		t.Errorf("Escape close: onboarded=%v pending=%v", onboardingHasOnboarded(dir), onboardingIsPending(dir))
	}
	if deps.closed != 1 {
		t.Errorf("closed hook called %d times", deps.closed)
	}
}

func TestOnboardingStartFreshAndExistingProfiles(t *testing.T) {
	// Existing profile: settings.ini present, no marker. Never interrupted.
	apptest.Reset()
	oldDir := t.TempDir()
	if err := os.WriteFile(filepath.Join(oldDir, "settings.ini"), nil, 0o644); err != nil {
		t.Fatal(err)
	}
	old := newLauncherWith(oldDir)
	startOnboardingFeature(old)
	if onboardingWizard != nil || onboardingOpen() {
		t.Fatal("existing profile opened onboarding")
	}
	if old.panel != nil {
		t.Error("existing profile start created the palette unexpectedly")
	}

	// Existing profile with only a ranking file (older Go install) is also left alone.
	apptest.Reset()
	rankDir := t.TempDir()
	if err := os.WriteFile(filepath.Join(rankDir, "ranking.tsv"), []byte("app:/x\t1\t0\t0\t\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	ranked := newLauncherWith(rankDir)
	startOnboardingFeature(ranked)
	if onboardingWizard != nil || onboardingOpen() {
		t.Fatal("ranking profile opened onboarding")
	}

	// Fresh profile: wizard opens, pending marker is written, palette stays closed.
	apptest.Reset()
	freshDir := t.TempDir()
	fresh := newLauncherWith(freshDir)
	fresh.now = func() float64 { return 1700000000 }
	fresh.iconOf = func(mygo.InstalledApp) *ui.Bitmap { return nil }
	startOnboardingFeature(fresh)
	if !onboardingOpen() || onboardingWizard == nil {
		t.Fatal("fresh profile did not open onboarding")
	}
	if !onboardingIsPending(freshDir) || onboardingHasOnboarded(freshDir) {
		t.Errorf("fresh start markers: pending=%v onboarded=%v",
			onboardingIsPending(freshDir), onboardingHasOnboarded(freshDir))
	}
	if fresh.panel != nil {
		t.Error("palette was created while the wizard is up")
	}
	st := onboardingWizard
	if st.win == nil || st.win.Title() != "Welcome to NanoCast" {
		t.Fatalf("wizard window = %v title %q", st.win, func() string {
			if st.win == nil {
				return ""
			}
			return st.win.Title()
		}())
	}
	// The command entry reopens the wizard.
	found := false
	for _, cmd := range fresh.commands {
		if cmd.title == "Onboarding…" {
			found = true
		}
	}
	if !found {
		t.Error("Onboarding… command missing from the palette")
	}
	// Closing the wizard writes the marker and clears the pending one.
	st.win.Close()
	if !onboardingHasOnboarded(freshDir) || onboardingIsPending(freshDir) {
		t.Errorf("after closing wizard: onboarded=%v pending=%v",
			onboardingHasOnboarded(freshDir), onboardingIsPending(freshDir))
	}
	if onboardingWizard != nil || onboardingOpen() {
		t.Error("wizard still reported open after close")
	}
	if fresh.panel != nil {
		fresh.panel.Hide()
	}
}

func TestOnboardingScenesRender(t *testing.T) {
	scenes := []struct {
		name   string
		step   onboardingStep
		hotkey string
		notice string
	}{
		{"onboarding-welcome", onboardingWelcome, "Alt+Space", ""},
		{"onboarding-import", onboardingImport, "Alt+Space", ""},
		{"onboarding-shortcut", onboardingShortcut, "Alt+Space", ""},
		{"onboarding-shortcut-taken", onboardingShortcut, "Ctrl+Alt+Space",
			"Alt+Space is taken, so NanoCast is using Ctrl+Alt+Space."},
	}
	outDir := os.Getenv("ONBOARDING_SNAP_DIR")
	for _, sc := range scenes {
		deps := &fakeOnboardingDeps{hotkey: sc.hotkey, notice: sc.notice}
		st := newOnboarding(t.TempDir(), deps)
		st.loadShortcutState()
		st.step.Set(sc.step)
		img := ui.Render(st.view, onboardingWidth, onboardingHeight, 1)
		if got := img.Bounds().Size(); got.X != onboardingWidth || got.Y != onboardingHeight {
			t.Errorf("%s rendered %v, want %dx%d", sc.name, got, onboardingWidth, onboardingHeight)
		}
		if outDir != "" {
			if err := os.MkdirAll(outDir, 0o755); err != nil {
				t.Fatal(err)
			}
			f, err := os.Create(filepath.Join(outDir, sc.name+".png"))
			if err != nil {
				t.Fatal(err)
			}
			if err := png.Encode(f, img); err != nil {
				f.Close()
				t.Fatal(err)
			}
			if err := f.Close(); err != nil {
				t.Fatal(err)
			}
		}
	}
}
