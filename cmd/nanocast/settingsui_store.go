package main

import (
	"fmt"
	"net/url"
	"strconv"
	"strings"
	"time"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

// Hooks wired to the other NanoCast feature files at merge time.
// shortcut: replace with settings.go / main.go / ai / onboarding / dictation implementations at merge.
var (
	// saveAIKey stores an AI provider key (the AI feature owns DPAPI storage).
	saveAIKey = func(provider, key string) error { return nil }
	// settingsUIOpenOnboardingHook reopens the welcome / setup wizard.
	settingsUIOpenOnboardingHook = func() { openOnboarding() }
	// settingsUISettingsChangedHook applies saved settings (the settings.go reload hook).
	settingsUISettingsChangedHook = func() {}
	// settingsUIHotkeyFreeHook reports whether a hotkey can be registered (or is already ours).
	settingsUIHotkeyFreeHook = settingsUIDefaultHotkeyFree
	// settingsUIProbeHotkey checks whether another app already holds an accelerator.
	settingsUIProbeHotkey = func(acc string) bool {
		if err := mygo.GlobalShortcut.Register(acc, func() {}); err != nil {
			return false
		}
		mygo.GlobalShortcut.Unregister(acc)
		return true
	}
	// settingsUIStartAtLoginHook and settingsUISetStartAtLoginHook read and write the login item.
	settingsUIStartAtLoginHook    = func() bool { return mygo.App.OpenAtLogin() }
	settingsUISetStartAtLoginHook = func(on bool) error { return mygo.App.SetOpenAtLogin(on) }
	// settingsUIOpenPathHook opens a file, folder or URL with the system's handler.
	settingsUIOpenPathHook = func(path string) error { return mygo.Shell.OpenPath(path) }
	// settingsUIChooseFolderHook picks a folder (used by Sync folder Browse...).
	settingsUIChooseFolderHook = settingsUIDefaultChooseFolder
	// settingsUIDictationLanguagesHook lists the dictation language choices.
	settingsUIDictationLanguagesHook = settingsUIDefaultDictationLanguages
	// settingsUISpeechPackStatusHook describes the speech pack state for a language tag.
	settingsUISpeechPackStatusHook = settingsUIDefaultSpeechPackStatus
	// settingsUIInstallSpeechPackHook starts the Windows speech pack installer for a tag.
	settingsUIInstallSpeechPackHook = func(tag string) error { return nil }
	// settingsUIAliasKnownTargetsHook lists app names/IDs and command IDs for the alias warning.
	settingsUIAliasKnownTargetsHook = settingsUIDefaultAliasKnownTargets
	// settingsUIOpenQuicklinkHook opens an expanded quicklink target.
	settingsUIOpenQuicklinkHook = func(target string) error { return settingsUIOpenPathHook(target) }
	// settingsUIClipboardTextHook reads the clipboard for {clipboard} quicklink previews.
	settingsUIClipboardTextHook = func() string { return mygo.Clipboard.ReadText() }
)

// settingsUINewStore returns the settings.ini store the window edits.
// Tests swap in newSUIMemStore.
var settingsUINewStore = func(l *launcher) settingsUIStore { return &suiIniStore{} }

// settingsUIDefaultHotkeyFree mirrors C++ settingsHotkeyFree: the launcher's
// own shortcuts are free, malformed keys are not, and everything else is
// probed against the OS so a hotkey another app owns is refused.
func settingsUIDefaultHotkeyFree(text string) bool {
	if winOnly(text) {
		return true
	}
	key, ok := parseHotkey(text)
	if !ok {
		return false
	}
	acc := formatHotkey(key.Mods, key.VK)
	if acc == "" {
		return false
	}
	if mygo.GlobalShortcut.IsRegistered(acc) {
		return true
	}
	return settingsUIProbeHotkey(acc)
}

func settingsUIDefaultChooseFolder() (string, bool) {
	paths, err := mygo.Dialog.Open(mygo.OpenDialogOptions{
		Title:     "Choose a synced folder (OneDrive or Dropbox)",
		Directory: true,
	})
	if err != nil || len(paths) == 0 {
		return "", false
	}
	return paths[0], true
}

func settingsUIDefaultAliasKnownTargets(l *launcher) []string {
	var out []string
	if l != nil {
		for i := range l.commands {
			out = append(out, l.commands[i].id)
		}
		for _, app := range l.apps.Peek() {
			out = append(out, app.Name, app.ID)
		}
	}
	return out
}

// suiEntry is one key=value line of a settings.ini section.
type suiEntry struct {
	Key   string
	Value string
}

// settingsUIStore is the tiny settings.ini surface the Settings window and the
// alias/quicklink editors use. It is deliberately small so settings.go can
// implement it directly at merge.
type settingsUIStore interface {
	Get(section, key string) (string, bool)
	Set(section, key, value string)
	Save() error
	Reload() error
	// Entries lists a section's key=value entries in file order, skipping
	// comments, blanks and malformed or empty-value lines.
	Entries(section string) []suiEntry
	// ReplaceSection rewrites one section's entries and persists the file.
	ReplaceSection(section string, entries []suiEntry) error
}

// suiMemStore is a minimal ordered in-memory store good enough for tests and
// for the window to work before the settings.go adapter lands.
// shortcut: replace with settings.go API at merge; Save/Reload are no-ops here.
type suiMemStore struct {
	sections map[string][]suiEntry // keyed by lower-case section name
}

func newSUIMemStore() *suiMemStore {
	return &suiMemStore{sections: map[string][]suiEntry{}}
}

func (m *suiMemStore) Get(section, key string) (string, bool) {
	for _, e := range m.sections[strings.ToLower(section)] {
		if strings.EqualFold(e.Key, key) {
			return e.Value, true
		}
	}
	return "", false
}

func (m *suiMemStore) Set(section, key, value string) {
	if m.sections == nil {
		m.sections = map[string][]suiEntry{}
	}
	name := strings.ToLower(section)
	entries := m.sections[name]
	for i := range entries {
		if strings.EqualFold(entries[i].Key, key) {
			entries[i] = suiEntry{Key: key, Value: value}
			m.sections[name] = entries
			return
		}
	}
	m.sections[name] = append(entries, suiEntry{Key: key, Value: value})
}

func (m *suiMemStore) Save() error   { return nil }
func (m *suiMemStore) Reload() error { return nil }

func (m *suiMemStore) Entries(section string) []suiEntry {
	src := m.sections[strings.ToLower(section)]
	if len(src) == 0 {
		return nil
	}
	return append([]suiEntry(nil), src...)
}

func (m *suiMemStore) ReplaceSection(section string, entries []suiEntry) error {
	if m.sections == nil {
		m.sections = map[string][]suiEntry{}
	}
	m.sections[strings.ToLower(section)] = append([]suiEntry(nil), entries...)
	return nil
}

// ---- Settings values (mirrors src/settings.h) ------------------------------

type suiValues struct {
	hotkey, clipboardHotkey, uninstallKey string
	checkUpdates                          bool
	confirmSystemCommands                 bool
	snippetKeywords                       bool
	clipboardHistory                      bool
	syncEnabled                           bool
	syncFolder                            string
	extensionsEnabled                     bool
	quickActionsEnabled                   bool
	cameraEnabled                         bool
	mcpEnabled                            bool
	dictationEnabled                      bool
	dictationLanguage                     string
	aiEnabled                             bool
	aiProvider                            string // "openai-compatible" or "anthropic"
	aiModel                               string
	aiBaseURL                             string
}

func suiTruthy(v string) bool {
	switch strings.ToLower(strings.TrimSpace(v)) {
	case "1", "on", "true", "yes":
		return true
	}
	return false
}

func suiNormalizeProvider(v string) string {
	switch strings.ToLower(strings.TrimSpace(v)) {
	case "anthropic", "claude":
		return "anthropic"
	}
	return "openai-compatible"
}

func (v suiValues) normalized() suiValues {
	v.hotkey = strings.TrimSpace(v.hotkey)
	v.clipboardHotkey = strings.TrimSpace(v.clipboardHotkey)
	v.uninstallKey = strings.TrimSpace(v.uninstallKey)
	v.dictationLanguage = strings.TrimSpace(v.dictationLanguage)
	v.aiModel = strings.TrimSpace(v.aiModel)
	v.aiBaseURL = strings.TrimSpace(v.aiBaseURL)
	v.syncFolder = strings.TrimSpace(v.syncFolder)
	return v
}

func loadSUIValues(store settingsUIStore) suiValues {
	raw := func(section, key string) (string, bool) { return store.Get(section, key) }
	str := func(section, key string) string {
		if v, ok := raw(section, key); ok {
			return strings.TrimSpace(v)
		}
		return ""
	}
	flag := func(section, key string) bool {
		v, ok := raw(section, key)
		return ok && suiTruthy(v)
	}
	v := suiValues{
		uninstallKey:          "Delete",
		confirmSystemCommands: true,
		clipboardHistory:      true,
		aiProvider:            "openai-compatible",
	}
	v.hotkey = str("General", "hotkey")
	v.clipboardHotkey = str("General", "clipboardHotkey")
	if found, ok := raw("General", "uninstallKey"); ok {
		v.uninstallKey = strings.TrimSpace(found)
	}
	v.checkUpdates = flag("General", "checkUpdates")
	if found, ok := raw("General", "confirmSystemCommands"); ok {
		s := strings.ToLower(strings.TrimSpace(found))
		v.confirmSystemCommands = s == "" || (s != "0" && s != "off" && s != "false" && s != "no")
	}
	v.snippetKeywords = flag("General", "snippetKeywords")
	if found, ok := raw("General", "clipboardHistory"); ok {
		v.clipboardHistory = !strings.EqualFold(strings.TrimSpace(found), "off")
	}
	v.syncEnabled = flag("General", "syncEnabled")
	v.syncFolder = str("General", "syncFolder")
	v.extensionsEnabled = flag("Extensions", "enabled")
	v.quickActionsEnabled = flag("QuickActions", "enabled")
	v.cameraEnabled = flag("Camera", "enabled")
	v.mcpEnabled = flag("MCP", "enabled")
	v.dictationEnabled = flag("Dictation", "enabled")
	v.dictationLanguage = str("Dictation", "language")
	v.aiEnabled = flag("AI", "enabled")
	if found, ok := raw("AI", "provider"); ok {
		v.aiProvider = suiNormalizeProvider(found)
	}
	v.aiModel = str("AI", "model")
	v.aiBaseURL = str("AI", "baseUrl")
	if v.aiBaseURL == "" {
		v.aiBaseURL = str("AI", "base_url")
	}
	return v
}

// applySUIValues writes only the fields that changed from before to after into
// store (without saving), returning whether anything changed.
func applySUIValues(store settingsUIStore, before, after suiValues) bool {
	b, a := before.normalized(), after.normalized()
	changed := false
	setText := func(section, key, x, y string) {
		if x == y {
			return
		}
		store.Set(section, key, y)
		changed = true
	}
	setFlag := func(section, key string, x, y bool) {
		if x == y {
			return
		}
		if y {
			store.Set(section, key, "1")
		} else {
			store.Set(section, key, "0")
		}
		changed = true
	}
	setText("General", "hotkey", b.hotkey, a.hotkey)
	setText("General", "clipboardHotkey", b.clipboardHotkey, a.clipboardHotkey)
	setText("General", "uninstallKey", b.uninstallKey, a.uninstallKey)
	setFlag("General", "checkUpdates", b.checkUpdates, a.checkUpdates)
	setFlag("General", "confirmSystemCommands", b.confirmSystemCommands, a.confirmSystemCommands)
	setFlag("General", "snippetKeywords", b.snippetKeywords, a.snippetKeywords)
	if b.clipboardHistory != a.clipboardHistory {
		if a.clipboardHistory {
			store.Set("General", "clipboardHistory", "on")
		} else {
			store.Set("General", "clipboardHistory", "off")
		}
		changed = true
	}
	setFlag("General", "syncEnabled", b.syncEnabled, a.syncEnabled)
	setText("General", "syncFolder", b.syncFolder, a.syncFolder)
	setFlag("Extensions", "enabled", b.extensionsEnabled, a.extensionsEnabled)
	setFlag("QuickActions", "enabled", b.quickActionsEnabled, a.quickActionsEnabled)
	setFlag("Camera", "enabled", b.cameraEnabled, a.cameraEnabled)
	setFlag("MCP", "enabled", b.mcpEnabled, a.mcpEnabled)
	setFlag("Dictation", "enabled", b.dictationEnabled, a.dictationEnabled)
	setText("Dictation", "language", b.dictationLanguage, a.dictationLanguage)
	setFlag("AI", "enabled", b.aiEnabled, a.aiEnabled)
	if b.aiProvider != a.aiProvider {
		store.Set("AI", "provider", a.aiProvider)
		changed = true
	}
	setText("AI", "model", b.aiModel, a.aiModel)
	baseKey := "baseUrl"
	if _, ok := store.Get("AI", "baseUrl"); !ok {
		if _, legacy := store.Get("AI", "base_url"); legacy {
			baseKey = "base_url"
		}
	}
	setText("AI", baseKey, b.aiBaseURL, a.aiBaseURL)
	return changed
}

// ---- Validation (mirrors settings::validate) --------------------------------

type suiIssues struct {
	hotkey, clipboardHotkey, uninstallKey, aiBaseURL string
}

func (i suiIssues) ok() bool {
	return i.hotkey == "" && i.clipboardHotkey == "" && i.uninstallKey == "" && i.aiBaseURL == ""
}

func validateSUIValues(values suiValues) suiIssues {
	v := values.normalized()
	var issues suiIssues
	var launcher, clipboard suiHotkey
	var launcherOK, clipboardOK bool
	if v.hotkey != "" {
		if parsed, ok := parseSUIHotkey(v.hotkey); ok {
			launcher, launcherOK = parsed, true
		} else if !suiIsWinOnly(v.hotkey) {
			issues.hotkey = "Not a hotkey NanoCast can read."
		}
	}
	if v.clipboardHotkey != "" {
		if parsed, ok := parseSUIHotkey(v.clipboardHotkey); ok {
			clipboard, clipboardOK = parsed, true
		} else {
			issues.clipboardHotkey = "Not a hotkey NanoCast can read."
		}
	}
	if v.clipboardHistory && launcherOK && clipboardOK && launcher == clipboard {
		issues.hotkey = "Already used by Clipboard History."
		issues.clipboardHotkey = "Already used by the launcher hotkey."
	}
	if v.uninstallKey != "" {
		if _, ok := parseSUIHotkey(v.uninstallKey); !ok {
			issues.uninstallKey = "Not a key NanoCast can read."
		}
	}
	if v.aiBaseURL != "" {
		issues.aiBaseURL = validateSUIAIBaseURL(v.aiBaseURL)
	}
	return issues
}

func suiIsLoopbackHost(host string) bool {
	h := strings.ToLower(host)
	return h == "localhost" || h == "127.0.0.1" || h == "::1"
}

func validateSUIAIBaseURL(raw string) string {
	raw = strings.TrimSpace(raw)
	if raw == "" || len(raw) >= 4096 {
		return "Enter a valid provider base URL."
	}
	u, err := url.Parse(raw)
	if err != nil || u.Host == "" || u.Hostname() == "" {
		return "Enter a valid provider base URL."
	}
	if !strings.EqualFold(u.Scheme, "http") && !strings.EqualFold(u.Scheme, "https") {
		return "Enter a valid provider base URL."
	}
	if !strings.EqualFold(u.Scheme, "https") && !suiIsLoopbackHost(u.Hostname()) {
		return "Remote AI providers require an HTTPS base URL."
	}
	return ""
}

// ---- Hotkey parsing and capture formatting (mirrors hotkey.h + formatHotkey) --

type suiMods uint8

const (
	suiModCtrl suiMods = 1 << iota
	suiModAlt
	suiModShift
	suiModWin
)

type suiHotkey struct {
	mods suiMods
	key  string // canonical lower-case key token
}

func suiIsWinOnly(text string) bool { return strings.EqualFold(strings.TrimSpace(text), "win") }

var suiHotkeyModNames = map[string]suiMods{
	"ctrl": suiModCtrl, "control": suiModCtrl, "alt": suiModAlt, "shift": suiModShift, "win": suiModWin,
}

var suiHotkeyKeyNames = map[string]string{
	"space": "space", "tab": "tab", "enter": "enter", "esc": "esc",
	"backspace": "backspace", "insert": "insert", "delete": "delete",
	"home": "home", "end": "end", "pageup": "pageup", "pagedown": "pagedown",
	"up": "up", "down": "down", "left": "left", "right": "right",
}

func parseSUIHotkey(text string) (suiHotkey, bool) {
	var h suiHotkey
	seenKey := false
	for start := 0; start <= len(text); {
		plus := -1
		if start+1 <= len(text) {
			if i := strings.IndexByte(text[start+1:], '+'); i >= 0 {
				plus = start + 1 + i
			}
		}
		if plus < 0 {
			plus = len(text)
		}
		part := strings.Trim(text[start:plus], " \t")
		start = plus + 1
		if part == "" {
			return suiHotkey{}, false
		}
		part = strings.ToLower(part)
		if mod, ok := suiHotkeyModNames[part]; ok {
			h.mods |= mod
			continue
		}
		key := ""
		if k, ok := suiHotkeyKeyNames[part]; ok {
			key = k
		} else if len(part) == 1 && ((part[0] >= 'a' && part[0] <= 'z') || (part[0] >= '0' && part[0] <= '9')) {
			key = strings.ToUpper(part)
		} else if len(part) >= 2 && len(part) <= 3 && part[0] == 'f' {
			if n, err := strconv.Atoi(part[1:]); err == nil && n >= 1 && n <= 24 && strconv.Itoa(n) == part[1:] {
				key = "f" + strconv.Itoa(n)
			}
		} else if len([]rune(part)) == 1 {
			key = part
		}
		if key == "" {
			return suiHotkey{}, false
		}
		if seenKey {
			return suiHotkey{}, false
		}
		h.key = key
		seenKey = true
	}
	if !seenKey {
		return suiHotkey{}, false
	}
	return h, true
}

func suiCapturedKeyName(k ui.Key) string {
	switch {
	case k >= ui.KeyA && k <= ui.KeyZ:
		return string(rune('A' + (k - ui.KeyA)))
	case k >= ui.Key0 && k <= ui.Key9:
		return string(rune('0' + (k - ui.Key0)))
	case k >= ui.KeyF1 && k <= ui.KeyF12:
		return fmt.Sprintf("F%d", int(k-ui.KeyF1)+1)
	}
	switch k {
	case ui.KeySpace:
		return "Space"
	case ui.KeyTab:
		return "Tab"
	case ui.KeyEnter:
		return "Enter"
	case ui.KeyEscape:
		return "Esc"
	case ui.KeyBackspace:
		return "Backspace"
	case ui.KeyInsert:
		return "Insert"
	case ui.KeyDelete:
		return "Delete"
	case ui.KeyHome:
		return "Home"
	case ui.KeyEnd:
		return "End"
	case ui.KeyPageUp:
		return "PageUp"
	case ui.KeyPageDown:
		return "PageDown"
	case ui.KeyUp:
		return "Up"
	case ui.KeyDown:
		return "Down"
	case ui.KeyLeft:
		return "Left"
	case ui.KeyRight:
		return "Right"
	case ui.KeyMinus:
		return "-"
	case ui.KeyEqual:
		return "="
	case ui.KeyComma:
		return ","
	case ui.KeyPeriod:
		return "."
	case ui.KeySlash:
		return "/"
	case ui.KeySemicolon:
		return ";"
	case ui.KeyQuote:
		return "'"
	case ui.KeyBracketLeft:
		return "["
	case ui.KeyBracketRight:
		return "]"
	case ui.KeyBackslash:
		return "\\"
	case ui.KeyBackquote:
		return "`"
	}
	return ""
}

func formatSUIHotkey(mods ui.Modifiers, key ui.Key) string {
	name := suiCapturedKeyName(key)
	if name == "" {
		return ""
	}
	var out strings.Builder
	if mods&ui.Ctrl != 0 {
		out.WriteString("Ctrl+")
	}
	if mods&ui.Alt != 0 {
		out.WriteString("Alt+")
	}
	if mods&ui.Shift != 0 {
		out.WriteString("Shift+")
	}
	if mods&ui.Super != 0 {
		out.WriteString("Win+")
	}
	out.WriteString(name)
	text := out.String()
	if _, ok := parseSUIHotkey(text); !ok {
		return ""
	}
	return text
}

// ---- Dictation languages and speech packs (mirrors dictationlanguages.h) -----

type suiLanguage struct {
	Tag   string
	Label string
}

var suiSpeechLocales = []string{
	"de-DE", "en-AU", "en-CA", "en-GB", "en-IN", "en-US", "es-ES", "es-MX",
	"fr-CA", "fr-FR", "it-IT", "ja-JP", "pt-BR", "zh-Hans-CN", "zh-Hant-HK", "zh-Hant-TW",
}

var suiSpeechLocaleNames = map[string]string{
	"de-DE":      "German (Germany)",
	"en-AU":      "English (Australia)",
	"en-CA":      "English (Canada)",
	"en-GB":      "English (United Kingdom)",
	"en-IN":      "English (India)",
	"en-US":      "English (United States)",
	"es-ES":      "Spanish (Spain)",
	"es-MX":      "Spanish (Mexico)",
	"fr-CA":      "French (Canada)",
	"fr-FR":      "French (France)",
	"it-IT":      "Italian (Italy)",
	"ja-JP":      "Japanese (Japan)",
	"pt-BR":      "Portuguese (Brazil)",
	"zh-Hans-CN": "Chinese (Simplified, China)",
	"zh-Hant-HK": "Chinese (Traditional, Hong Kong)",
	"zh-Hant-TW": "Chinese (Traditional, Taiwan)",
}

func settingsUIDefaultDictationLanguages(saved string) []suiLanguage {
	out := []suiLanguage{{Tag: "", Label: "Windows default"}}
	for _, tag := range suiSpeechLocales {
		label := suiSpeechLocaleNames[tag]
		if label == "" {
			label = tag
		}
		out = append(out, suiLanguage{Tag: tag, Label: label})
	}
	saved = strings.TrimSpace(saved)
	if saved != "" {
		found := false
		for _, l := range out {
			if strings.EqualFold(l.Tag, saved) {
				found = true
				break
			}
		}
		if !found {
			out = append(out, suiLanguage{Tag: saved, Label: saved})
		}
	}
	return out
}

func suiLanguageOption(l suiLanguage) string {
	if l.Tag == "" {
		return l.Label
	}
	if l.Label == l.Tag {
		return l.Tag
	}
	return l.Label + " (" + l.Tag + ")"
}

func suiLanguageOptionForTag(tag string, langs []suiLanguage) string {
	for _, l := range langs {
		if strings.EqualFold(l.Tag, tag) {
			return suiLanguageOption(l)
		}
	}
	return strings.TrimSpace(tag)
}

func suiLanguageTagFor(text string, langs []suiLanguage) string {
	t := strings.TrimSpace(text)
	for _, l := range langs {
		if strings.EqualFold(l.Label, t) || strings.EqualFold(suiLanguageOption(l), t) ||
			(l.Tag != "" && strings.EqualFold(l.Tag, t)) {
			return l.Tag
		}
	}
	return t
}

func suiValidLocaleTag(tag string) bool {
	if tag == "" || !strings.Contains(tag, "-") || len(tag) > 35 {
		return false
	}
	for _, part := range strings.Split(tag, "-") {
		if part == "" || len(part) > 8 {
			return false
		}
		for _, r := range part {
			if !((r >= 'a' && r <= 'z') || (r >= 'A' && r <= 'Z') || (r >= '0' && r <= '9')) {
				return false
			}
		}
	}
	return true
}

func suiSupportedSpeechLocale(tag string) bool {
	for _, locale := range suiSpeechLocales {
		if strings.EqualFold(locale, tag) {
			return true
		}
	}
	return false
}

type suiSpeechStatus struct {
	Label   string
	Desc    string
	Enabled bool
}

func settingsUIDefaultSpeechPackStatus(tag string) suiSpeechStatus {
	tag = strings.TrimSpace(tag)
	switch {
	case tag == "":
		return suiSpeechStatus{Label: "Default", Desc: "Uses the Windows speech language."}
	case !suiSupportedSpeechLocale(tag):
		return suiSpeechStatus{Label: "Install", Desc: "Select a supported language above."}
	default:
		return suiSpeechStatus{Label: "Install", Desc: "Download from Windows Update as administrator.", Enabled: true}
	}
}

// ---- Alias/Quicklink list editor logic (mirrors userlists.h + listeditors.h) --

func suiParseUserList(text string) []suiEntry {
	var entries []suiEntry
	start := 0
	for start <= len(text) {
		end := start
		for end < len(text) && text[end] != 0 && text[end] != '\n' {
			end++
		}
		line := strings.TrimSpace(strings.ReplaceAll(text[start:end], "\r", ""))
		start = end + 1
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := strings.TrimSpace(line[:eq])
		value := strings.TrimSpace(line[eq+1:])
		if key != "" && value != "" {
			entries = append(entries, suiEntry{Key: key, Value: value})
		}
	}
	return entries
}

func suiHasLineBreakOrNul(s string) bool {
	return strings.ContainsAny(s, "\r\n\x00")
}

func validateSUIListName(rawName string, entries []suiEntry, excludeIndex int) string {
	if suiHasLineBreakOrNul(rawName) {
		return "Names cannot contain line breaks."
	}
	name := strings.TrimSpace(rawName)
	if name == "" {
		return "Enter a name."
	}
	if strings.ContainsRune(name, '=') {
		return "Names cannot contain '='."
	}
	if name[0] == ';' || name[0] == '#' {
		return "Names cannot start with ';' or '#'."
	}
	for i, e := range entries {
		if i != excludeIndex && strings.EqualFold(e.Key, name) {
			return "A name like this already exists."
		}
	}
	return ""
}

func validateSUIListTarget(rawTarget string, quicklink bool) string {
	if suiHasLineBreakOrNul(rawTarget) {
		return "Targets cannot contain line breaks."
	}
	if strings.TrimSpace(rawTarget) == "" {
		if quicklink {
			return "Enter a URL or path."
		}
		return "Enter an app name, app ID, or command ID."
	}
	return ""
}

func suiTargetKnown(rawTarget string, known []string) bool {
	target := strings.TrimSpace(rawTarget)
	if target == "" {
		return false
	}
	for _, k := range known {
		if strings.EqualFold(k, target) {
			return true
		}
	}
	return false
}

func suiIsAlpha(r rune) bool { return (r >= 'a' && r <= 'z') || (r >= 'A' && r <= 'Z') }
func suiIsDigit(r rune) bool { return r >= '0' && r <= '9' }

func suiLooksLikeQuicklinkTarget(rawTarget string) bool {
	t := strings.TrimSpace(rawTarget)
	if t == "" {
		return false
	}
	if open := strings.IndexByte(t, '{'); open >= 0 && strings.IndexByte(t[open+1:], '}') >= 0 {
		return true
	}
	rs := []rune(t)
	if len(rs) >= 3 && suiIsAlpha(rs[0]) && rs[1] == ':' && (rs[2] == '\\' || rs[2] == '/') {
		return true
	}
	if strings.HasPrefix(t, `\\`) || strings.HasPrefix(t, "//") || t[0] == '/' || t[0] == '\\' {
		return true
	}
	if strings.ContainsRune(t, '\\') {
		return true
	}
	if strings.HasPrefix(t, "./") || strings.HasPrefix(t, "../") || strings.HasPrefix(t, `.\`) || strings.HasPrefix(t, `..\`) {
		return true
	}
	if colon := strings.IndexByte(t, ':'); colon >= 2 {
		scheme := suiIsAlpha(rs[0])
		for i := 1; scheme && i < colon; i++ {
			c := rs[i]
			scheme = suiIsAlpha(c) || suiIsDigit(c) || c == '+' || c == '-' || c == '.'
		}
		rest := t[colon+1:]
		allDigits := rest != ""
		for _, c := range rest {
			if !suiIsDigit(c) {
				allDigits = false
			}
		}
		if scheme && rest != "" && !allDigits {
			return true
		}
	}
	host := t
	if i := strings.IndexAny(host, "/?#"); i >= 0 {
		host = host[:i]
	}
	if host == "" || strings.ContainsAny(host, " \t") {
		return false
	}
	if port := strings.LastIndexByte(host, ':'); port >= 0 {
		digits := port+1 < len(host)
		for i := port + 1; digits && i < len(host); i++ {
			if !suiIsDigit(rune(host[i])) {
				digits = false
			}
		}
		if !digits {
			return false
		}
		host = host[:port]
	}
	dots := 0
	labelStart := 0
	for i := 0; i <= len(host); i++ {
		if i != len(host) && host[i] != '.' {
			continue
		}
		if i == labelStart {
			return false
		}
		if i < len(host) {
			dots++
		}
		labelStart = i + 1
	}
	if dots < 1 {
		return false
	}
	tld := host[strings.LastIndexByte(host, '.')+1:]
	if len(tld) < 2 || !suiIsAlpha(rune(tld[0])) {
		return false
	}
	for _, c := range tld {
		if !suiIsAlpha(c) {
			return false
		}
	}
	return true
}

// expandSUIQuicklink replaces the display tokens used by Test/Open; it is a
// small preview, not the launcher's full quicklink expansion.
// shortcut: reuse quicklinks.go expansion at merge when available.
func expandSUIQuicklink(target string, now time.Time, clip string) string {
	t := strings.TrimSpace(target)
	if t == "" {
		return ""
	}
	if !strings.ContainsRune(t, '{') {
		return t
	}
	web := strings.HasPrefix(strings.ToLower(t), "http://") || strings.HasPrefix(strings.ToLower(t), "https://")
	encode := func(s string) string {
		if web {
			return url.QueryEscape(s)
		}
		return s
	}
	r := strings.NewReplacer(
		"{query}", "",
		"{clipboard}", encode(clip),
		"{date}", now.Format("2006-01-02"),
		"{time}", now.Format("15:04"),
		"{datetime}", now.Format("2006-01-02 15:04"),
	)
	return r.Replace(t)
}
