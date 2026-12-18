package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"unicode/utf16"
)

func hasText(text, part string) bool { return strings.Contains(text, part) }

func TestSettingsValues(t *testing.T) {
	d := loadSettingsValues(settingsTemplate)
	if d.Hotkey != "" || d.ClipboardHotkey != "" || d.UninstallKey != "Delete" {
		t.Errorf("template hotkeys = %+v", d)
	}
	if d.CheckUpdates || !d.ConfirmSystemCommands || d.SnippetKeywords || !d.ClipboardHistory {
		t.Errorf("template general flags = %+v", d)
	}
	if d.ExtensionsEnabled || d.QuickActionsEnabled || d.CameraEnabled || d.MCPEnabled {
		t.Errorf("template feature flags = %+v", d)
	}
	if d.DictationEnabled || d.DictationLanguage != "" || d.AIEnabled ||
		d.AIProvider != aiProviderOpenAICompatible || d.AIModel != "" || d.AIBaseURL != "" ||
		d.SyncEnabled || d.SyncFolder != "" {
		t.Errorf("template other values = %+v", d)
	}

	// Same fixture as tests/settings_test.cpp, with comments and sections.
	templ := "; top comment\r\n[General]\r\n; hotkey comment\r\n; hotkey=Ctrl+Shift+Space\r\n" +
		"; uninstallKey looks missing\r\n[Extensions]\r\n; enabled=1\r\n[mcp]\r\nenabled=on\r\n"
	d = loadSettingsValues(templ)
	if d.Hotkey != "" || d.ClipboardHotkey != "" || d.UninstallKey != "Delete" ||
		d.CheckUpdates || !d.ConfirmSystemCommands || d.SnippetKeywords || !d.ClipboardHistory ||
		d.ExtensionsEnabled || d.QuickActionsEnabled || d.CameraEnabled || !d.MCPEnabled ||
		d.DictationEnabled || d.DictationLanguage != "" || d.AIEnabled ||
		d.AIProvider != aiProviderOpenAICompatible || d.AIModel != "" || d.AIBaseURL != "" ||
		d.SyncEnabled || d.SyncFolder != "" {
		t.Errorf("template fixture loaded = %+v", d)
	}

	full := "; keep me\r\n[General]\r\nhotkey = Ctrl+Alt+Space\r\nclipboardHotkey=Alt+Shift+V\r\n" +
		"uninstallKey=Shift+Delete\r\ncheckUpdates=yes\r\nconfirmSystemCommands=off\r\nsnippetKeywords=1\r\n" +
		"clipboardHistory=OFF\r\nsyncEnabled=true\r\nsyncFolder = C:\\Sync \r\nunknown=keep\r\n" +
		"[Extensions]\r\nenabled=1\r\n[QuickActions]\r\nenabled=0\r\n[Camera]\r\nenabled=1\r\n" +
		"[MCP]\r\nenabled=1\r\n[Dictation]\r\nenabled=1\r\nlanguage=en-US\r\n" +
		"[AI]\r\nenabled=1\r\nprovider=claude\r\nmodel=gpt-4o-mini\r\nbaseUrl=http://localhost:11434/v1\r\n" +
		"[Aliases]\r\nvs=Visual Studio Code\r\n"
	v := loadSettingsValues(full)
	if v.Hotkey != "Ctrl+Alt+Space" || v.ClipboardHotkey != "Alt+Shift+V" || v.UninstallKey != "Shift+Delete" {
		t.Errorf("full hotkeys = %+v", v)
	}
	if !v.CheckUpdates || v.ConfirmSystemCommands || !v.SnippetKeywords || v.ClipboardHistory {
		t.Errorf("full flags = %+v", v)
	}
	if !v.SyncEnabled || v.SyncFolder != "C:\\Sync" || !v.ExtensionsEnabled || v.QuickActionsEnabled ||
		!v.CameraEnabled || !v.MCPEnabled || !v.DictationEnabled || v.DictationLanguage != "en-US" ||
		!v.AIEnabled || v.AIProvider != aiProviderAnthropic || v.AIModel != "gpt-4o-mini" ||
		v.AIBaseURL != "http://localhost:11434/v1" {
		t.Errorf("full values = %+v", v)
	}

	off := loadSettingsValues("[General]\r\nuninstallKey=\r\n")
	if off.UninstallKey != "" {
		t.Errorf("explicit empty uninstallKey = %q", off.UninstallKey)
	}
	if !loadSettingsValues("[General]\r\nconfirmSystemCommands=\r\n").ConfirmSystemCommands {
		t.Error("blank confirmSystemCommands turned off")
	}

	// Unchanged values leave the text byte-for-byte alone.
	same, changed := applySettingsText(full, v, v)
	if changed || same != full {
		t.Errorf("unchanged apply changed=%v", changed)
	}

	next := v
	next.Hotkey = "Ctrl+Shift+Space"
	next.UninstallKey = ""
	next.ConfirmSystemCommands = true
	next.ClipboardHistory = true
	next.ExtensionsEnabled = false
	next.QuickActionsEnabled = true
	next.AIProvider = aiProviderOpenAICompatible
	next.AIModel = "llama3"
	next.AIBaseURL = ""
	next.SyncEnabled = false
	next.DictationLanguage = "fr-FR"
	updated, changed := applySettingsText(full, v, next)
	if !changed {
		t.Fatal("apply reported no change")
	}
	for _, want := range []string{
		"; keep me\r\n[General]\r\n",
		"hotkey=Ctrl+Shift+Space\r\n",
		"uninstallKey=\r\n",
		"confirmSystemCommands=1\r\n",
		"clipboardHistory=on\r\n",
		"unknown=keep\r\n",
		"[Extensions]\r\nenabled=0\r\n",
		"[QuickActions]\r\nenabled=1\r\n",
		"[AI]\r\nenabled=1\r\nprovider=openai-compatible\r\nmodel=llama3\r\nbaseUrl=\r\n",
		"[Dictation]\r\nenabled=1\r\nlanguage=fr-FR\r\n",
		"[Aliases]\r\nvs=Visual Studio Code\r\n",
		"syncEnabled=0\r\n",
	} {
		if !hasText(updated, want) {
			t.Errorf("updated missing %q:\n%s", want, updated)
		}
	}
	reread := loadSettingsValues(updated)
	if reread.Hotkey != "Ctrl+Shift+Space" || reread.UninstallKey != "" ||
		!reread.ConfirmSystemCommands || !reread.ClipboardHistory ||
		reread.ExtensionsEnabled || !reread.QuickActionsEnabled ||
		reread.AIProvider != aiProviderOpenAICompatible || reread.AIModel != "llama3" ||
		reread.AIBaseURL != "" || reread.DictationLanguage != "fr-FR" || reread.SyncEnabled {
		t.Errorf("reread = %+v", reread)
	}

	// A legacy base_url key is updated in place instead of adding baseUrl.
	legacy := loadSettingsValues("[AI]\r\nbase_url=https://old.example/v1\r\n")
	if legacy.AIBaseURL != "https://old.example/v1" {
		t.Errorf("legacy base_url = %q", legacy.AIBaseURL)
	}
	legacyNext := legacy
	legacyNext.AIBaseURL = "https://new.example/v1"
	legacyText, changed := applySettingsText("[AI]\r\nbase_url=https://old.example/v1\r\n", legacy, legacyNext)
	if !changed || !hasText(legacyText, "base_url=https://new.example/v1\r\n") || hasText(legacyText, "baseUrl=") {
		t.Errorf("legacy update = %v %q", changed, legacyText)
	}

	// Missing sections are appended without touching what was there.
	empty := loadSettingsValues("; only comment\r\n")
	setFromEmpty := empty
	setFromEmpty.ExtensionsEnabled = true
	setFromEmpty.AIEnabled = true
	setFromEmpty.DictationEnabled = true
	setFromEmpty.SyncEnabled = true
	setFromEmpty.SyncFolder = "C:\\Users\\me\\OneDrive"
	setFromEmpty.ClipboardHistory = false
	added, changed := applySettingsText("; only comment\r\n", empty, setFromEmpty)
	if !changed {
		t.Fatal("append reported no change")
	}
	for _, want := range []string{
		"; only comment\r\n\r\n[General]\r\nclipboardHistory=off\r\nsyncEnabled=1\r\n",
		"syncFolder=C:\\Users\\me\\OneDrive\r\n",
		"[Extensions]\r\nenabled=1\r\n",
		"[AI]\r\nenabled=1\r\n",
		"[Dictation]\r\nenabled=1\r\n",
	} {
		if !hasText(added, want) {
			t.Errorf("appended missing %q:\n%s", want, added)
		}
	}
	again := loadSettingsValues(added)
	if again.SyncFolder != "C:\\Users\\me\\OneDrive" || again.ClipboardHistory ||
		!again.ExtensionsEnabled || !again.AIEnabled || !again.DictationEnabled || !again.SyncEnabled {
		t.Errorf("again = %+v", again)
	}

	// Validation: hotkey syntax, conflicts and provider URLs.
	if issues := validateSettings(settingsValues{}); !issues.ok() {
		t.Errorf("zero values issues = %+v", issues)
	}
	bad := settingsValues{
		Hotkey:          "Hyper+Space",
		ClipboardHotkey: "Ctrl+A+B",
		UninstallKey:    "Ctrl+",
		AIBaseURL:       "ftp://example.com",
	}
	issues := validateSettings(bad)
	if issues.ok() || issues.Hotkey != "Not a hotkey NanoCast can read." ||
		issues.ClipboardHotkey != "Not a hotkey NanoCast can read." ||
		issues.UninstallKey != "Not a key NanoCast can read." ||
		issues.AIBaseURL != "Enter a valid provider base URL." {
		t.Errorf("bad issues = %+v", issues)
	}
	bad.AIBaseURL = "http://example.com/v1"
	if validateSettings(bad).AIBaseURL == "" {
		t.Error("remote http base URL accepted")
	}
	bad.AIBaseURL = "https://api.example.com/v1"
	if validateSettings(bad).AIBaseURL != "" {
		t.Error("https base URL rejected")
	}
	bad.AIBaseURL = "http://127.0.0.1:8080/v1"
	if validateSettings(bad).AIBaseURL != "" {
		t.Error("loopback http base URL rejected")
	}
	okEmpty := settingsValues{UninstallKey: ""}
	if issues := validateSettings(okEmpty); !issues.ok() {
		t.Errorf("empty optional fields issues = %+v", issues)
	}
	okEmpty.Hotkey = "win"
	if issues := validateSettings(okEmpty); !issues.ok() {
		t.Errorf("Win-only launcher hotkey issues = %+v", issues)
	}
	okEmpty.ClipboardHotkey = "Win"
	if validateSettings(okEmpty).ClipboardHotkey == "" {
		t.Error("Win-only clipboard hotkey accepted")
	}
	clash := settingsValues{Hotkey: "Ctrl+Alt+Space", ClipboardHotkey: "ctrl+alt+space", ClipboardHistory: true}
	if issues := validateSettings(clash); issues.Hotkey != "Already used by Clipboard History." ||
		issues.ClipboardHotkey != "Already used by the launcher hotkey." {
		t.Errorf("conflict issues = %+v", issues)
	}
	clash.ClipboardHistory = false
	if issues := validateSettings(clash); !issues.ok() {
		t.Errorf("conflict with clipboard off = %+v", issues)
	}
}

func TestSettingsStoreAPI(t *testing.T) {
	settingsMu.Lock()
	oldPath, oldText, oldHooks := settingsFilePath, settingsCacheText, settingsReloadHooks
	settingsMu.Unlock()
	defer func() {
		settingsMu.Lock()
		settingsFilePath, settingsCacheText, settingsReloadHooks = oldPath, oldText, oldHooks
		settingsMu.Unlock()
	}()

	dir := t.TempDir()
	path := configureSettings(dir)
	if path != filepath.Join(dir, "settings.ini") {
		t.Fatalf("path = %q", path)
	}
	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	template := string(data)
	if !strings.HasPrefix(template, "; NanoCast settings.") || !strings.Contains(template, "\r\n[General]\r\n") ||
		!strings.Contains(template, "like `.") || !strings.Contains(template, "€20 to $") ||
		!strings.Contains(template, "[Dictation]\r\n; enabled=1\r\n") ||
		!strings.HasSuffix(template, "; language=en-US\r\n") {
		t.Errorf("template contents wrong: %q", template)
	}
	if settingString("General", "hotkey", "Alt+Space") != "Alt+Space" {
		t.Error("default settingString")
	}
	if !settingBool("General", "confirmSystemCommands", true) || settingBool("General", "checkUpdates", false) {
		t.Error("default settingBool")
	}

	// The template is never overwritten on the next configure.
	if err := os.WriteFile(path, []byte("; custom\r\n[General]\r\nunknown=keep\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	configureSettings(dir)
	if got := settingString("General", "unknown", ""); got != "keep" {
		t.Errorf("configure overwrote settings: %q", got)
	}

	// Writes preserve comments/unknown keys and notify listeners.
	calls := 0
	onSettingsReload(func() { calls++ })
	if err := setSetting("General", "hotkey", "Ctrl+Shift+Space"); err != nil {
		t.Fatal(err)
	}
	raw, _ := os.ReadFile(path)
	if !strings.Contains(string(raw), "; custom\r\n") || !strings.Contains(string(raw), "unknown=keep\r\n") {
		t.Errorf("setSetting lost text: %q", raw)
	}
	if settingString("General", "hotkey", "") != "Ctrl+Shift+Space" || calls != 1 {
		t.Errorf("after set: hotkey=%q calls=%d", settingString("General", "hotkey", ""), calls)
	}
	if err := setSetting("General", "checkUpdates", "yes"); err != nil {
		t.Fatal(err)
	}
	if !settingBool("General", "checkUpdates", false) || calls != 2 {
		t.Errorf("bool after set = %v calls=%d", settingBool("General", "checkUpdates", false), calls)
	}

	// External edit + reload sees new values.
	if err := os.WriteFile(path, []byte("[General]\r\nhotkey=Alt+Space\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if settingString("General", "hotkey", "") != "Ctrl+Shift+Space" {
		t.Error("cache changed without reload")
	}
	reloadSettingsFile()
	if settingString("General", "hotkey", "") != "Alt+Space" || calls != 3 {
		t.Errorf("after reload: hotkey=%q calls=%d", settingString("General", "hotkey", ""), calls)
	}

	// UTF-16LE files written by the C++ settings window are read too.
	units := utf16.Encode([]rune("[General]\r\nhotkey=Ctrl+Alt+Space\r\n"))
	encoded := []byte{0xFF, 0xFE}
	for _, u := range units {
		encoded = append(encoded, byte(u), byte(u>>8))
	}
	if err := os.WriteFile(path, encoded, 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	if got := settingString("General", "hotkey", ""); got != "Ctrl+Alt+Space" {
		t.Errorf("UTF-16 read = %q", got)
	}
}

func TestAppearanceBlurSetting(t *testing.T) {
	dir := t.TempDir()
	paletteWriteSettings(t, dir, "[Appearance]\r\nblur=0\r\n")
	if l := newLauncherWith(dir); l.useGlass {
		t.Error("blur=0 left glass on")
	}
	paletteWriteSettings(t, dir, "[Appearance]\r\nblur=1\r\n")
	if l := newLauncherWith(dir); !l.useGlass {
		t.Error("blur=1 left glass off")
	}
	paletteWriteSettings(t, dir, "[Appearance]\r\n")
	if l := newLauncherWith(dir); !l.useGlass {
		t.Error("blank blur should keep glass on")
	}
	if l := newLauncherWith(t.TempDir()); !l.useGlass {
		t.Error("missing blur line should default to on")
	}
}
