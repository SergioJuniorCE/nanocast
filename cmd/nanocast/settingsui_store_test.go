package main

import (
	"testing"
	"time"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func TestSUIValuesLoadApplyAndValidate(t *testing.T) {
	store := newSUIMemStore()
	defaults := loadSUIValues(store)
	if defaults.hotkey != "" || defaults.clipboardHotkey != "" || defaults.uninstallKey != "Delete" {
		t.Errorf("default hotkeys = %+v", defaults)
	}
	if defaults.checkUpdates || !defaults.confirmSystemCommands || defaults.snippetKeywords || !defaults.clipboardHistory {
		t.Errorf("default flags = %+v", defaults)
	}
	if defaults.aiProvider != "openai-compatible" || defaults.dictationLanguage != "" || defaults.syncEnabled {
		t.Errorf("default features = %+v", defaults)
	}

	store.Set("General", "hotkey", " Ctrl+Alt+Space ")
	store.Set("General", "clipboardHotkey", "Alt+Shift+V")
	store.Set("General", "uninstallKey", "")
	store.Set("General", "checkUpdates", "yes")
	store.Set("General", "confirmSystemCommands", "off")
	store.Set("General", "snippetKeywords", "1")
	store.Set("General", "clipboardHistory", "OFF")
	store.Set("General", "syncEnabled", "true")
	store.Set("General", "syncFolder", ` C:\Sync `)
	store.Set("Extensions", "enabled", "1")
	store.Set("QuickActions", "enabled", "0")
	store.Set("Camera", "enabled", "1")
	store.Set("MCP", "enabled", "1")
	store.Set("Dictation", "enabled", "1")
	store.Set("Dictation", "language", "en-US")
	store.Set("AI", "enabled", "1")
	store.Set("AI", "provider", "claude")
	store.Set("AI", "model", "gpt-4o-mini")
	store.Set("AI", "base_url", "http://localhost:11434/v1")
	v := loadSUIValues(store)
	if v.hotkey != "Ctrl+Alt+Space" || v.clipboardHotkey != "Alt+Shift+V" || v.uninstallKey != "" {
		t.Errorf("loaded hotkeys = %+v", v)
	}
	if !v.checkUpdates || v.confirmSystemCommands || !v.snippetKeywords || v.clipboardHistory {
		t.Errorf("loaded flags = %+v", v)
	}
	if !v.syncEnabled || v.syncFolder != `C:\Sync` {
		t.Errorf("loaded sync = %+v", v)
	}
	if !v.extensionsEnabled || v.quickActionsEnabled || !v.cameraEnabled || !v.mcpEnabled {
		t.Errorf("loaded features = %+v", v)
	}
	if !v.dictationEnabled || v.dictationLanguage != "en-US" || !v.aiEnabled {
		t.Errorf("loaded dictation/ai = %+v", v)
	}
	if v.aiProvider != "anthropic" || v.aiModel != "gpt-4o-mini" || v.aiBaseURL != "http://localhost:11434/v1" {
		t.Errorf("loaded AI = %+v", v)
	}

	// Unchanged values write nothing.
	before := v
	if applySUIValues(store, before, before) {
		t.Error("apply of unchanged values reported a change")
	}
	next := before
	next.hotkey = "Ctrl+Shift+Space"
	next.uninstallKey = ""
	next.confirmSystemCommands = true
	next.clipboardHistory = true
	next.extensionsEnabled = false
	next.aiProvider = "openai-compatible"
	next.aiModel = "llama3"
	next.aiBaseURL = "https://new.example/v1"
	next.syncEnabled = false
	next.dictationLanguage = "fr-FR"
	if !applySUIValues(store, before, next) {
		t.Fatal("apply of changed values reported no change")
	}
	if got, _ := store.Get("General", "hotkey"); got != "Ctrl+Shift+Space" {
		t.Errorf("hotkey = %q", got)
	}
	if got, ok := store.Get("General", "uninstallKey"); !ok || got != "" {
		t.Errorf("uninstallKey = %q, %v", got, ok)
	}
	if got, _ := store.Get("General", "confirmSystemCommands"); got != "1" {
		t.Errorf("confirmSystemCommands = %q", got)
	}
	if got, _ := store.Get("General", "clipboardHistory"); got != "on" {
		t.Errorf("clipboardHistory = %q", got)
	}
	if got, _ := store.Get("General", "syncEnabled"); got != "0" {
		t.Errorf("syncEnabled = %q", got)
	}
	if got, _ := store.Get("Extensions", "enabled"); got != "0" {
		t.Errorf("Extensions enabled = %q", got)
	}
	if got, _ := store.Get("Dictation", "language"); got != "fr-FR" {
		t.Errorf("Dictation language = %q", got)
	}
	if got, _ := store.Get("AI", "provider"); got != "openai-compatible" {
		t.Errorf("provider = %q", got)
	}
	// The legacy base_url key is updated in place instead of adding baseUrl.
	if got, _ := store.Get("AI", "base_url"); got != "https://new.example/v1" {
		t.Errorf("base_url = %q", got)
	}
	if _, ok := store.Get("AI", "baseUrl"); ok {
		t.Errorf("baseUrl was added beside legacy base_url")
	}

	// Validation mirrors settings_test.cpp.
	if issues := validateSUIValues(suiValues{}); !issues.ok() {
		t.Errorf("zero values invalid: %+v", issues)
	}
	bad := suiValues{
		hotkey: "Hyper+Space", clipboardHotkey: "Ctrl+A+B", uninstallKey: "Ctrl+", aiBaseURL: "ftp://example.com",
	}
	issues := validateSUIValues(bad)
	if issues.hotkey != "Not a hotkey NanoCast can read." ||
		issues.clipboardHotkey != "Not a hotkey NanoCast can read." ||
		issues.uninstallKey != "Not a key NanoCast can read." ||
		issues.aiBaseURL != "Enter a valid provider base URL." {
		t.Errorf("validation = %+v", issues)
	}
	for _, baseURL := range []string{"http://example.com/v1", "https://", "not a url"} {
		bad.aiBaseURL = baseURL
		if validateSUIValues(bad).aiBaseURL == "" {
			t.Errorf("%q was accepted as an AI base URL", baseURL)
		}
	}
	if got := validateSUIValues(suiValues{aiBaseURL: "http://example.com/v1"}).aiBaseURL; got != "Remote AI providers require an HTTPS base URL." {
		t.Errorf("remote http base URL error = %q", got)
	}
	for _, baseURL := range []string{"https://api.example.com/v1", "http://localhost:8080/v1", "http://127.0.0.1:8080/v1", "http://[::1]:8080/v1"} {
		if got := validateSUIValues(suiValues{aiBaseURL: baseURL}).aiBaseURL; got != "" {
			t.Errorf("%q rejected: %q", baseURL, got)
		}
	}

	// Win alone is valid only for the launcher hotkey.
	if issues := validateSUIValues(suiValues{hotkey: "win"}); !issues.ok() {
		t.Errorf("launcher hotkey win rejected: %+v", issues)
	}
	if issues := validateSUIValues(suiValues{clipboardHotkey: "Win"}); issues.clipboardHotkey == "" {
		t.Error("clipboard hotkey Win accepted")
	}

	// Conflict messages.
	clash := suiValues{hotkey: "Ctrl+Alt+Space", clipboardHotkey: "ctrl+alt+space", clipboardHistory: true}
	conflict := validateSUIValues(clash)
	if conflict.hotkey != "Already used by Clipboard History." || conflict.clipboardHotkey != "Already used by the launcher hotkey." {
		t.Errorf("conflict = %+v", conflict)
	}
	clash.clipboardHistory = false
	if got := validateSUIValues(clash); !got.ok() {
		t.Errorf("conflict with clipboard history off: %+v", got)
	}
}

func TestSUIHotkeyParseAndCapture(t *testing.T) {
	valid := []string{"Alt+Space", "Ctrl+Alt+Space", "Ctrl+Shift+K", "Win+F12", "F24", "Delete", "Ctrl++"}
	for _, text := range valid {
		if _, ok := parseSUIHotkey(text); !ok {
			t.Errorf("parseSUIHotkey(%q) failed", text)
		}
	}
	for _, text := range []string{"", "Win", "Hyper+Space", "Ctrl+A+B", "Ctrl+", "Ctrl+Alt", "F01", "F25", "a+b"} {
		if _, ok := parseSUIHotkey(text); ok {
			t.Errorf("parseSUIHotkey(%q) succeeded", text)
		}
	}
	if got := formatSUIHotkey(ui.Ctrl|ui.Alt, ui.KeySpace); got != "Ctrl+Alt+Space" {
		t.Errorf("format Ctrl+Alt+Space = %q", got)
	}
	if got := formatSUIHotkey(ui.Alt, ui.KeySpace); got != "Alt+Space" {
		t.Errorf("format Alt+Space = %q", got)
	}
	if got := formatSUIHotkey(0, ui.KeyDelete); got != "Delete" {
		t.Errorf("format Delete = %q", got)
	}
	if got := formatSUIHotkey(ui.Ctrl|ui.Shift, ui.KeyK); got != "Ctrl+Shift+K" {
		t.Errorf("format Ctrl+Shift+K = %q", got)
	}
	if got := formatSUIHotkey(ui.Super, ui.KeyF12); got != "Win+F12" {
		t.Errorf("format Win+F12 = %q", got)
	}
	if got := formatSUIHotkey(ui.Ctrl, ui.KeyUnknown); got != "" {
		t.Errorf("format modifier key = %q, want empty", got)
	}
}

func TestSUIListValidationAndParsing(t *testing.T) {
	entries := suiParseUserList(" vs = Visual Studio Code \n; comment\n# comment\nbroken\nempty=\n=blank\n= \nkey=a=b\n")
	if len(entries) != 2 || entries[0].Key != "vs" || entries[0].Value != "Visual Studio Code" || entries[1].Key != "key" || entries[1].Value != "a=b" {
		t.Errorf("parsed entries = %+v", entries)
	}
	if got := suiParseUserList(""); len(got) != 0 {
		t.Errorf("empty list = %+v", got)
	}
	entries = []suiEntry{{Key: "Google", Value: "https://google.com"}, {Key: "café", Value: "Notepad"}}
	cases := []struct {
		name    string
		exclude int
		want    string
	}{
		{"", -1, "Enter a name."},
		{"   \t ", -1, "Enter a name."},
		{"bad=name", -1, "Names cannot contain '='."},
		{"line\nbreak", -1, "Names cannot contain line breaks."},
		{"line\rbreak", -1, "Names cannot contain line breaks."},
		{";comment", -1, "Names cannot start with ';' or '#'."},
		{"#hashed", -1, "Names cannot start with ';' or '#'."},
		{"google", -1, "A name like this already exists."},
		{"GOOGLE", -1, "A name like this already exists."},
		{"new name", -1, ""},
		{"Über", -1, ""},
		{"google", 0, ""},
		{"google", 1, "A name like this already exists."},
		{"  Google  ", 0, ""},
	}
	for _, c := range cases {
		if got := validateSUIListName(c.name, entries, c.exclude); got != c.want {
			t.Errorf("validateSUIListName(%q, %d) = %q, want %q", c.name, c.exclude, got, c.want)
		}
	}
	if got := validateSUIListTarget("", false); got != "Enter an app name, app ID, or command ID." {
		t.Errorf("empty alias target = %q", got)
	}
	if got := validateSUIListTarget("   ", true); got != "Enter a URL or path." {
		t.Errorf("empty quicklink target = %q", got)
	}
	if got := validateSUIListTarget("a\nb", false); got != "Targets cannot contain line breaks." {
		t.Errorf("line break target = %q", got)
	}
	if got := validateSUIListTarget("https://example.com/?q=a=b&x={query}", true); got != "" {
		t.Errorf("valid quicklink target rejected: %q", got)
	}
	if !suiTargetKnown("notepad", []string{"Notepad", "nanocast:clipboard"}) ||
		!suiTargetKnown("NANOCAST:CLIPBOARD", []string{"Notepad", "nanocast:clipboard"}) ||
		suiTargetKnown("Unknown", []string{"Notepad"}) ||
		suiTargetKnown("", []string{"Notepad"}) {
		t.Error("targetKnown mismatch")
	}
	yes := []string{
		"https://example.com/?q={query}",
		"http://localhost:8080/x",
		"mailto:someone@example.com",
		"example.com",
		"example.com/path?q=1",
		`C:\Users\me\Notes`,
		"C:/Users/me/Notes",
		`\\server\share\file.txt`,
		"file:///C:/Docs/x",
		"{query}",
	}
	for _, target := range yes {
		if !suiLooksLikeQuicklinkTarget(target) {
			t.Errorf("looksLikeQuicklinkTarget(%q) = false", target)
		}
	}
	for _, target := range []string{"not a link", "justwords", ""} {
		if suiLooksLikeQuicklinkTarget(target) {
			t.Errorf("looksLikeQuicklinkTarget(%q) = true", target)
		}
	}
	if got := expandSUIQuicklink("https://example.com/?q={query}", time.Unix(0, 0), "a b"); got != "https://example.com/?q=" {
		t.Errorf("expand web = %q", got)
	}
	if got := expandSUIQuicklink(`C:\Docs\{clipboard}.txt`, time.Unix(0, 0), "a b"); got != `C:\Docs\a b.txt` {
		t.Errorf("expand path = %q", got)
	}
}

func TestSUISpeechAndLanguageHelpers(t *testing.T) {
	langs := settingsUIDefaultDictationLanguages("nl-NL")
	if langs[0].Tag != "" || langs[len(langs)-1].Tag != "nl-NL" {
		t.Errorf("language choices = %+v", langs)
	}
	if got := suiLanguageTagFor("Spanish (Spain) (es-ES)", langs); got != "es-ES" {
		t.Errorf("language tag = %q", got)
	}
	if got := suiLanguageTagFor("es-MX", langs); got != "es-MX" {
		t.Errorf("language tag fallback = %q", got)
	}
	if !suiValidLocaleTag("es-MX") || suiValidLocaleTag("spanish") || suiValidLocaleTag("es MX") {
		t.Error("locale tag validation mismatch")
	}
	if !suiSupportedSpeechLocale("ES-es") || suiSupportedSpeechLocale("nl-NL") {
		t.Error("speech locale support mismatch")
	}
	st := settingsUIDefaultSpeechPackStatus("")
	if st.Label != "Default" || st.Enabled {
		t.Errorf("default pack status = %+v", st)
	}
	st = settingsUIDefaultSpeechPackStatus("es-MX")
	if st.Label != "Install" || !st.Enabled {
		t.Errorf("es-MX pack status = %+v", st)
	}
	st = settingsUIDefaultSpeechPackStatus("nl-NL")
	if st.Enabled || st.Label != "Install" {
		t.Errorf("unsupported pack status = %+v", st)
	}
}

func installSUITestHooks(t *testing.T) {
	t.Helper()
	savedSaveAIKey := saveAIKey
	savedOpenOnboarding := settingsUIOpenOnboardingHook
	savedChanged := settingsUISettingsChangedHook
	savedHotkeyFree := settingsUIHotkeyFreeHook
	savedStartGet := settingsUIStartAtLoginHook
	savedStartSet := settingsUISetStartAtLoginHook
	savedOpenPath := settingsUIOpenPathHook
	savedChooseFolder := settingsUIChooseFolderHook
	savedLanguages := settingsUIDictationLanguagesHook
	savedSpeechStatus := settingsUISpeechPackStatusHook
	savedInstallSpeech := settingsUIInstallSpeechPackHook
	savedAliasTargets := settingsUIAliasKnownTargetsHook
	savedOpenQuicklink := settingsUIOpenQuicklinkHook
	savedClipboard := settingsUIClipboardTextHook
	saveAIKey = func(provider, key string) error { return nil }
	settingsUIOpenOnboardingHook = func() {}
	settingsUISettingsChangedHook = func() {}
	settingsUIHotkeyFreeHook = func(string) bool { return true }
	settingsUIStartAtLoginHook = func() bool { return false }
	settingsUISetStartAtLoginHook = func(bool) error { return nil }
	settingsUIOpenPathHook = func(string) error { return nil }
	settingsUIChooseFolderHook = func() (string, bool) { return "", false }
	settingsUIDictationLanguagesHook = settingsUIDefaultDictationLanguages
	settingsUISpeechPackStatusHook = settingsUIDefaultSpeechPackStatus
	settingsUIInstallSpeechPackHook = func(string) error { return nil }
	settingsUIAliasKnownTargetsHook = settingsUIDefaultAliasKnownTargets
	settingsUIOpenQuicklinkHook = func(target string) error { return settingsUIOpenPathHook(target) }
	settingsUIClipboardTextHook = func() string { return "" }
	t.Cleanup(func() {
		saveAIKey = savedSaveAIKey
		settingsUIOpenOnboardingHook = savedOpenOnboarding
		settingsUISettingsChangedHook = savedChanged
		settingsUIHotkeyFreeHook = savedHotkeyFree
		settingsUIStartAtLoginHook = savedStartGet
		settingsUISetStartAtLoginHook = savedStartSet
		settingsUIOpenPathHook = savedOpenPath
		settingsUIChooseFolderHook = savedChooseFolder
		settingsUIDictationLanguagesHook = savedLanguages
		settingsUISpeechPackStatusHook = savedSpeechStatus
		settingsUIInstallSpeechPackHook = savedInstallSpeech
		settingsUIAliasKnownTargetsHook = savedAliasTargets
		settingsUIOpenQuicklinkHook = savedOpenQuicklink
		settingsUIClipboardTextHook = savedClipboard
	})
}

func TestDefaultHotkeyFreeHook(t *testing.T) {
	saved := settingsUIProbeHotkey
	t.Cleanup(func() { settingsUIProbeHotkey = saved })
	var probed []string
	settingsUIProbeHotkey = func(acc string) bool {
		probed = append(probed, acc)
		return acc == "Ctrl+Alt+F22"
	}
	if !settingsUIDefaultHotkeyFree("Win") {
		t.Error("Win tap was not allowed")
	}
	if settingsUIDefaultHotkeyFree("Hyper+Space") {
		t.Error("unreadable hotkey was accepted")
	}
	if settingsUIDefaultHotkeyFree("Ctrl+Alt+F21") {
		t.Error("taken hotkey was accepted")
	}
	if !settingsUIDefaultHotkeyFree("ctrl+alt+f22") {
		t.Error("free hotkey was rejected")
	}
	if len(probed) != 2 || probed[0] != "Ctrl+Alt+F21" || probed[1] != "Ctrl+Alt+F22" {
		t.Errorf("probed = %v", probed)
	}

	const own = "Ctrl+Alt+F23"
	if err := mygo.GlobalShortcut.Register(own, func() {}); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { mygo.GlobalShortcut.Unregister(own) })
	probed = nil
	if !settingsUIDefaultHotkeyFree(own) {
		t.Error("app's own shortcut was rejected")
	}
	if len(probed) != 0 {
		t.Errorf("own shortcut was probed again: %v", probed)
	}
}
