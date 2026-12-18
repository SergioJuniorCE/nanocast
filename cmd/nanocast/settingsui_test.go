package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/egoist/mygo/ui"
)

func newSUITester(t *testing.T, w *settingsWindow) *ui.Tester {
	t.Helper()
	tt := ui.NewTester(w.view, suiWindowWidth, suiWindowHeight)
	t.Cleanup(tt.Close)
	return tt
}

func checkSUITesterClean(t *testing.T, tt *ui.Tester) {
	t.Helper()
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once outside a binding at %v", u)
	}
	if u := tt.OwnedWrites(); len(u) > 0 {
		t.Errorf("signals written in an owned scope at %v", u)
	}
	if u := tt.StaticEffects(); len(u) > 0 {
		t.Errorf("static effects at %v", u)
	}
}

func TestSettingsFeatureCommandsAndTray(t *testing.T) {
	l := testLauncher(t)
	if l.commandByID("nanocast:settings") == nil {
		t.Error("NanoCast Settings command missing")
	}
	if l.commandByID("nanocast:edit-aliases") == nil || l.commandByID("nanocast:edit-quicklinks") == nil {
		t.Error("alias/quicklink commands missing")
	}
	items := l.featureTrayItems()
	found := false
	for _, it := range items {
		if it.Label == "Settings..." {
			found = true
		}
	}
	if !found {
		t.Errorf("tray items = %+v", items)
	}
}

func TestSettingsGeneralPage(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	l.apps.Set(installed())
	store := newSUIMemStore()
	closed, applied, onboarded := 0, 0, 0
	loginSet := false
	settingsUISettingsChangedHook = func() { applied++ }
	settingsUIOpenOnboardingHook = func() { onboarded++ }
	settingsUISetStartAtLoginHook = func(on bool) error { loginSet = on; return nil }

	w := newSettingsWindow(l, store)
	w.close = func() { closed++ }
	tt := newSUITester(t, w)

	for _, title := range []string{"General", "Hotkeys", "Features", "AI", "Advanced", "Start at login", "Check for updates automatically"} {
		if !tt.HasText(title) {
			t.Fatalf("general page missing %q, texts %q", title, tt.Texts())
		}
	}
	if err := tt.Click("Check for updates automatically"); err != nil {
		t.Fatal(err)
	}
	if !tt.Checked("Check for updates automatically") {
		t.Error("toggle did not turn on")
	}
	if err := tt.Click("Start at login"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Record clipboard history"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Show welcome screen"); err != nil {
		t.Fatal(err)
	}
	if onboarded != 1 {
		t.Errorf("openOnboarding called %d times, want 1", onboarded)
	}
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if closed != 1 || applied != 1 {
		t.Errorf("after OK: closed=%d applied=%d, want 1/1", closed, applied)
	}
	if v, _ := store.Get("General", "checkUpdates"); v != "1" {
		t.Errorf("checkUpdates = %q, want 1", v)
	}
	if v, _ := store.Get("General", "clipboardHistory"); v != "off" {
		t.Errorf("clipboardHistory = %q, want off", v)
	}
	if !loginSet {
		t.Error("start at login was not written")
	}
	checkSUITesterClean(t, tt)

	// Cancel discards edits.
	w2 := newSettingsWindow(l, store)
	w2.close = func() { closed++ }
	tt2 := ui.NewTester(w2.view, suiWindowWidth, suiWindowHeight)
	defer tt2.Close()
	if err := tt2.Click("Confirm before system commands"); err != nil {
		t.Fatal(err)
	}
	if err := tt2.Click("Cancel"); err != nil {
		t.Fatal(err)
	}
	if _, ok := store.Get("General", "confirmSystemCommands"); ok {
		t.Error("Cancel wrote confirmSystemCommands")
	}
}

func TestSettingsHotkeysPage(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	store := newSUIMemStore()
	store.Set("General", "hotkey", "Alt+Space")
	closed, applied := 0, 0
	settingsUISettingsChangedHook = func() { applied++ }

	w := newSettingsWindow(l, store)
	w.close = func() { closed++ }
	tt := newSUITester(t, w)

	if err := tt.Click("Hotkeys"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Launcher hotkey") || !tt.HasText("Uninstall key") {
		t.Fatalf("hotkeys page missing rows, texts %q", tt.Texts())
	}
	if err := tt.Focus("Launcher hotkey"); err != nil {
		t.Fatal(err)
	}
	tt.Key(ui.Ctrl|ui.Alt, ui.KeySpace)
	if got := w.hotkey.Peek(); got != "Ctrl+Alt+Space" {
		t.Fatalf("captured launcher hotkey = %q, want Ctrl+Alt+Space", got)
	}
	if err := tt.Focus("Clipboard hotkey"); err != nil {
		t.Fatal(err)
	}
	tt.Key(ui.Ctrl|ui.Alt, ui.KeySpace)
	if got := w.clipHotkey.Peek(); got != "Ctrl+Alt+Space" {
		t.Fatalf("captured clipboard hotkey = %q", got)
	}
	if err := tt.Focus("Uninstall key"); err != nil {
		t.Fatal(err)
	}
	tt.Key(0, ui.KeyDelete)
	if got := w.uninstallKey.Peek(); got != "Delete" {
		t.Fatalf("captured uninstall key = %q, want Delete", got)
	}
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if closed != 0 {
		t.Fatalf("OK closed the window despite a hotkey conflict")
	}
	if !tt.HasText("Already used by Clipboard History.") || !tt.HasText("Already used by the launcher hotkey.") {
		t.Errorf("conflict messages missing, texts %q", tt.Texts())
	}
	if err := tt.Focus("Clipboard hotkey"); err != nil {
		t.Fatal(err)
	}
	tt.Key(ui.Shift, ui.KeyF5)
	if got := w.clipHotkey.Peek(); got != "Shift+F5" {
		t.Fatalf("clipboard hotkey = %q, want Shift+F5", got)
	}
	// A hotkey another app owns is refused with the right message.
	settingsUIHotkeyFreeHook = func(text string) bool { return text != "Shift+F5" }
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("That hotkey is taken by another app.") || closed != 0 {
		t.Errorf("taken hotkey message missing or window closed: closed=%d texts=%q", closed, tt.Texts())
	}
	settingsUIHotkeyFreeHook = func(string) bool { return true }
	if err := tt.Click("Clear uninstall key"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if closed != 1 || applied != 1 {
		t.Errorf("after OK: closed=%d applied=%d, want 1/1", closed, applied)
	}
	if v, _ := store.Get("General", "hotkey"); v != "Ctrl+Alt+Space" {
		t.Errorf("stored hotkey = %q", v)
	}
	if v, _ := store.Get("General", "clipboardHotkey"); v != "Shift+F5" {
		t.Errorf("stored clipboardHotkey = %q", v)
	}
	if v, ok := store.Get("General", "uninstallKey"); !ok {
		t.Errorf("uninstallKey was not stored after clearing it")
	} else if v != "" {
		t.Errorf("stored uninstallKey = %q, want empty", v)
	}
	checkSUITesterClean(t, tt)

	// The Clear buttons empty their field.
	tt3 := ui.NewTester(w.view, suiWindowWidth, suiWindowHeight)
	defer tt3.Close()
	if err := tt3.Click("Clear clipboard hotkey"); err != nil {
		t.Fatal(err)
	}
	if w.clipHotkey.Peek() != "" {
		t.Errorf("Clear left clipboard hotkey %q", w.clipHotkey.Peek())
	}
}

func TestSettingsFeaturesPage(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	store := newSUIMemStore()
	closed, applied := 0, 0
	installed := false
	installTag := ""
	settingsUISettingsChangedHook = func() { applied++ }
	settingsUISpeechPackStatusHook = func(tag string) suiSpeechStatus {
		if tag == "es-ES" {
			if installed {
				return suiSpeechStatus{Label: "Installed", Desc: "Ready for dictation."}
			}
			return suiSpeechStatus{Label: "Install", Desc: "Download from Windows Update as administrator.", Enabled: true}
		}
		return settingsUIDefaultSpeechPackStatus(tag)
	}
	settingsUIInstallSpeechPackHook = func(tag string) error {
		installTag = tag
		installed = true
		return nil
	}

	w := newSettingsWindow(l, store)
	w.close = func() { closed++ }
	tt := newSUITester(t, w)

	if err := tt.Click("Features"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Enable Extensions") || !tt.HasText("Enable Dictation") || !tt.HasText("Speech pack") {
		t.Fatalf("features page missing rows, texts %q", tt.Texts())
	}
	if err := tt.Click("Enable Extensions"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Enable Camera"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Enable Dictation"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Language"); err != nil {
		t.Fatal(err)
	}
	tt.Type("spanish")
	if !tt.HasText("Spanish (Spain) (es-ES)") {
		t.Fatalf("language search did not show Spanish, texts %q", tt.Texts())
	}
	if err := tt.Click("Spanish (Spain) (es-ES)"); err != nil {
		t.Fatal(err)
	}
	if got := w.currentLanguageTag(); got != "es-ES" {
		t.Fatalf("chosen language = %q, want es-ES", got)
	}
	tt.Frame()
	if err := tt.Click("Install"); err != nil {
		t.Fatal(err)
	}
	if installTag != "es-ES" {
		t.Errorf("speech pack install tag = %q, want es-ES", installTag)
	}
	if !tt.HasText("Ready for dictation.") {
		t.Errorf("speech status did not refresh, texts %q", tt.Texts())
	}
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if closed != 1 || applied != 1 {
		t.Errorf("after OK: closed=%d applied=%d", closed, applied)
	}
	if v, _ := store.Get("Extensions", "enabled"); v != "1" {
		t.Errorf("Extensions enabled = %q", v)
	}
	if v, _ := store.Get("Camera", "enabled"); v != "1" {
		t.Errorf("Camera enabled = %q", v)
	}
	if v, _ := store.Get("Dictation", "enabled"); v != "1" {
		t.Errorf("Dictation enabled = %q", v)
	}
	if v, _ := store.Get("Dictation", "language"); v != "es-ES" {
		t.Errorf("Dictation language = %q", v)
	}
	checkSUITesterClean(t, tt)
}

func TestSettingsAIPage(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	store := newSUIMemStore()
	closed, applied := 0, 0
	savedProvider, savedKey := "", ""
	settingsUISettingsChangedHook = func() { applied++ }
	saveAIKey = func(provider, key string) error {
		savedProvider, savedKey = provider, key
		return nil
	}

	w := newSettingsWindow(l, store)
	w.close = func() { closed++ }
	tt := newSUITester(t, w)

	if err := tt.Click("AI"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Enable AI") || !tt.HasText("Set API key...") || !tt.HasText("Open mcp.json") {
		t.Fatalf("AI page missing rows, texts %q", tt.Texts())
	}
	if err := tt.Click("Enable AI"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Provider"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Anthropic"); err != nil {
		t.Fatal(err)
	}
	if got := w.aiProvider.Peek(); got != "anthropic" {
		t.Fatalf("provider = %q, want anthropic", got)
	}
	if err := tt.Click("Model"); err != nil {
		t.Fatal(err)
	}
	tt.Type("claude-3-5-sonnet")
	if err := tt.Focus("Base URL"); err != nil {
		t.Fatal(err)
	}
	tt.Type("ftp://example.com")
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if closed != 0 || !tt.HasText("Enter a valid provider base URL.") {
		t.Fatalf("invalid base URL was accepted: closed=%d texts=%q", closed, tt.Texts())
	}
	w.aiBaseURL.Set("https://api.example.com/v1")
	tt.Frame()
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if closed != 1 || applied != 1 {
		t.Errorf("after OK: closed=%d applied=%d", closed, applied)
	}
	if v, _ := store.Get("AI", "enabled"); v != "1" {
		t.Errorf("AI enabled = %q", v)
	}
	if v, _ := store.Get("AI", "provider"); v != "anthropic" {
		t.Errorf("AI provider = %q", v)
	}
	if v, _ := store.Get("AI", "model"); v != "claude-3-5-sonnet" {
		t.Errorf("AI model = %q", v)
	}
	if v, _ := store.Get("AI", "baseUrl"); v != "https://api.example.com/v1" {
		t.Errorf("AI baseUrl = %q", v)
	}

	// Set API key commits settings then stores the key through saveAIKey.
	if err := tt.Click("Set API key..."); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Set AI API key") {
		t.Fatalf("API key dialog missing, texts %q", tt.Texts())
	}
	if err := tt.Focus("API key"); err != nil {
		t.Fatal(err)
	}
	tt.Type("sk-test-123")
	if err := tt.Click("Save API key"); err != nil {
		t.Fatal(err)
	}
	if savedProvider != "anthropic" || savedKey != "sk-test-123" {
		t.Errorf("saveAIKey got (%q, %q), want (anthropic, sk-test-123)", savedProvider, savedKey)
	}
	if tt.HasText("Set AI API key") {
		t.Error("API key dialog did not close")
	}

	// Open mcp.json creates it when missing and opens it.
	opened := ""
	settingsUIOpenPathHook = func(path string) error { opened = path; return nil }
	if err := tt.Click("Open mcp.json"); err != nil {
		t.Fatal(err)
	}
	mcpPath := filepath.Join(l.configDir, "mcp.json")
	if opened != mcpPath {
		t.Errorf("opened %q, want %q", opened, mcpPath)
	}
	if data, err := os.ReadFile(mcpPath); err != nil || !strings.Contains(string(data), "mcpServers") {
		t.Errorf("mcp.json = %q, %v", data, err)
	}
	checkSUITesterClean(t, tt)
}

func TestSettingsAdvancedPage(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	store := newSUIMemStore()
	closed, applied := 0, 0
	folder := filepath.Join(l.configDir, "synced")
	settingsUISettingsChangedHook = func() { applied++ }
	settingsUIChooseFolderHook = func() (string, bool) { return folder, true }
	openedPaths := []string{}
	settingsUIOpenPathHook = func(path string) error {
		openedPaths = append(openedPaths, path)
		return nil
	}

	w := newSettingsWindow(l, store)
	w.close = func() { closed++ }
	tt := newSUITester(t, w)

	if err := tt.Click("Advanced"); err != nil {
		t.Fatal(err)
	}
	if !tt.HasText("Enable Sync") || !tt.HasText("Sync folder") || !tt.HasText("Settings file") {
		t.Fatalf("advanced page missing rows, texts %q", tt.Texts())
	}
	if err := tt.Click("Browse for sync folder"); err != nil {
		t.Fatal(err)
	}
	if w.syncFolder.Peek() != folder || !w.syncEnabled.Peek() {
		t.Fatalf("browse set folder=%q sync=%v", w.syncFolder.Peek(), w.syncEnabled.Peek())
	}
	if err := tt.Click("Open settings.ini"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Open data folder"); err != nil {
		t.Fatal(err)
	}
	if len(openedPaths) != 2 || openedPaths[0] != filepath.Join(l.configDir, "settings.ini") || openedPaths[1] != l.configDir {
		t.Errorf("opened paths = %v", openedPaths)
	}
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if closed != 1 || applied != 1 {
		t.Errorf("after OK: closed=%d applied=%d", closed, applied)
	}
	if v, _ := store.Get("General", "syncEnabled"); v != "1" {
		t.Errorf("syncEnabled = %q", v)
	}
	if v, _ := store.Get("General", "syncFolder"); v != folder {
		t.Errorf("syncFolder = %q, want %q", v, folder)
	}
	checkSUITesterClean(t, tt)
}

func TestSettingsWinOnlyLauncherHotkeyCapture(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	store := newSUIMemStore()
	w := newSettingsWindow(l, store)
	w.close = func() {}
	tt := newSUITester(t, w)
	if err := tt.Click("Hotkeys"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Focus("Launcher hotkey"); err != nil {
		t.Fatal(err)
	}
	tt.CodeDown(ui.Super, ui.CodeSuperLeft)
	tt.CodeUp(0, ui.CodeSuperLeft)
	tt.Frame()
	if got := w.hotkey.Peek(); got != "Win" {
		t.Fatalf("launcher hotkey after lone Win = %q, want Win", got)
	}
	if err := tt.Focus("Clipboard hotkey"); err != nil {
		t.Fatal(err)
	}
	tt.CodeDown(ui.Super, ui.CodeSuperLeft)
	tt.CodeUp(0, ui.CodeSuperLeft)
	tt.Frame()
	if got := w.clipHotkey.Peek(); got != "" {
		t.Errorf("clipboard hotkey captured lone Win as %q", got)
	}
	if err := tt.Click("OK"); err != nil {
		t.Fatal(err)
	}
	if v, _ := store.Get("General", "hotkey"); v != "Win" {
		t.Errorf("stored launcher hotkey = %q, want Win", v)
	}
	checkSUITesterClean(t, tt)
}
