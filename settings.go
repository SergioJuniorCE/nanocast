// Settings core: settings.ini in %APPDATA%\NanoCast in the same format and
// with the same keys as the C++ launcher (src/settings.h), preserving
// comments and unknown keys on save. Other features read and write settings
// through settingString, settingBool, setSetting and onSettingsReload.
package main

import (
	"errors"
	"log"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"unicode/utf16"
)

// settingsTemplate is the first-run settings.ini, byte-for-byte the C++
// template (CRLF written on disk as Windows text mode did).
const settingsTemplate = `; NanoCast settings. After editing, choose Reload settings in the tray menu.
[General]
; The key that opens NanoCast: modifiers Ctrl, Alt, Shift, Win, then one key such as a letter,
; digit, F1-F24, Space, Tab, Enter, Esc, Up, or a character like ` + "`" + `. Unset: Alt+Space, or
; Ctrl+Alt+Space when another app holds Alt+Space.
; hotkey=Ctrl+Shift+Space
; A key that opens Clipboard History directly. Unset: open it from the launcher.
; clipboardHotkey=Alt+Shift+V
; off stops recording copies; what was kept stays until Clear clipboard history.
; clipboardHistory=off
; Snippets live in snippets.ini beside this file: [Name], an optional keyword= line, a ---
; line, the text to paste, and a line of === to end it. Placeholders include {clipboard},
; {date}, {time}, {datetime}, {day}, {uuid}, {cursor}, and format= / offset= options.
; 1 turns on expanding snippet keywords while typing in other apps (off by default).
; snippetKeywords=1
; 0 skips confirmation for Shut Down, Restart, Sign Out and Empty Recycle Bin.
; confirmSystemCommands=0
; 1 turns on automatic updates (off by default): checks GitHub Releases at most twice a day,
; downloads and verifies a newer NanoCast in the background, then installs it when NanoCast quits
; (MSI) or on next launch (zip). Check for Updates in the tray menu or launcher always works.
; checkUpdates=1
; The key that uninstalls the selected app, after asking. Modifiers work (Shift+Delete); empty turns it off.
; uninstallKey=Delete
; Gap in pixels between windows in a room, 0 to 64 (0 tiles edge to edge).
; windowGap=0
; 1 turns on Sync through a synced folder such as OneDrive (off by default). Set Sync Folder in
; the launcher picks and enables it; Sync Now and Sync Status are in the launcher too.
; syncEnabled=1
; The synced folder. Each PC writes NanoCast\<machine-id>.nanocast inside it.
; syncFolder=C:\Users\me\OneDrive

; The launcher shows the desktop blurred behind it, unless Transparency effects or high contrast
; say otherwise in Windows settings. 0 keeps it opaque.
[Appearance]
; blur=0

; Calculator currency: 100 usd to eur, €20 to $, and a bare 100 usd in your regional
; currency. Rates are ECB daily reference rates, fetched at most once a day and cached in
; currency-rates.txt beside this file; offline uses the cache. 0 turns currency off.
[Calculator]
; currency=1

; 1 turns on installed Raycast extensions in %APPDATA%\NanoCast\extensions (off by default).
[Extensions]
; enabled=1

; Quick actions act on the text selected in the previous app (off by default). Fix Grammar,
; Rewrite, Translate and Summarize need AI chat; case changes run locally. 1 turns them on.
[QuickActions]
; enabled=1

; Camera: live preview from the default webcam; Space or Enter takes a photo to the clipboard
; and saves a PNG in Pictures\NanoCast. Off by default.
[Camera]
; enabled=1

; Custom commands: Name=command line. {query} becomes the text typed after the name, as one
; quoted argument. A leading ! captures stdout/stderr (last 64 KB, 15 s timeout) and shows it
; in the palette; otherwise the command runs hidden.
; Scripts in %APPDATA%\NanoCast\scripts (*.cmd, *.bat, *.ps1, *.exe, *.lnk) are commands too.
[Commands]
; Say=cmd.exe /d /c echo {query}

; Named window sizes and positions, shown as commands. Name=left,top,width,height or
; Name=width,height (centered). Numbers are pixels; numbers ending in % are percentages
; of the work area on the window's display.
[WindowSizes]
; Left 60%=0%,0%,60%,100%
; Editor=10%,10%,80%,80%
; Terminal=960,540

; A global hotkey for any app or command, one per line: hotkey=app name, app ID or command ID.
[Hotkeys]
; Ctrl+Alt+T=Windows Terminal
; Ctrl+Alt+C=nanocast:clipboard
; Ctrl+Alt+L=layout:Office

; Short names for an app or command: alias=app name or app ID.
[Aliases]
; vs=Visual Studio Code

; Apps listed when the search is empty, in this order.
[Favorites]
; 1=Visual Studio Code
; 2=Calculator

; Links and paths that open from the launcher, as name=URL or path.
; {query} takes the text typed after the name; {clipboard} pastes the clipboard, {date} today's date.
[Quicklinks]
; Search Google=https://www.google.com/search?q={query}
; Notes=C:\Users\me\Notes

; Rows shown after search results that run with the typed text, in this order.
; items is a comma list of command IDs; empty uses the defaults: Ask Quick AI when AI is
; on, Search Snippets, Search Files, then quicklinks that use {query}.
[Fallbacks]
; items=nanocast:quick-ai, nanocast:snippets, nanocast:files, quicklink:Search Google

; AI is off by default. API keys are never stored here: run Set AI API Key from the
; launcher, which saves them encrypted with Windows DPAPI in ai-keys.bin beside this file.
; provider is openai-compatible (OpenAI, OpenRouter, Ollama, LM Studio) or anthropic.
; baseUrl defaults to OpenAI; for a local server use e.g. http://localhost:11434/v1
[AI]
; enabled=0
; provider=openai-compatible
; model=gpt-4o-mini
; baseUrl=https://api.openai.com/v1

; MCP servers: %APPDATA%\NanoCast\mcp.json (Claude Desktop's mcpServers format).
; 1 turns on the MCP Servers command (off by default). Servers run only when you connect one.
; AI chat can offer a server's tools when you enable it with MCP Tools in the chat window or
; add tools.<server-slug>=1 here (off by default per server). Servers start only when needed.
[MCP]
; enabled=1
; tools.everything=1

; Dictation uses Windows speech recognition (online). Off by default; 1 turns it on.
[Dictation]
; enabled=1
; Optional BCP-47 speech language such as en-US; unset uses the Windows speech language.
; language=en-US
`

var settingsTemplateCRLF = strings.ReplaceAll(settingsTemplate, "\n", "\r\n")

var (
	settingsMu          sync.RWMutex
	settingsFilePath    string
	settingsCacheText   string
	settingsReloadHooks []func()
)

// configureSettings points the settings API at dir/settings.ini, creating the
// first-run template when it is missing and caching its text.
func configureSettings(dir string) string {
	path := filepath.Join(dir, "settings.ini")
	if err := ensureDir(dir); err != nil {
		log.Print(err)
	}
	if err := ensureSettingsTemplate(path); err != nil {
		log.Print(err)
	}
	text, exists, err := readSettingsFile(path)
	if err != nil {
		log.Print(err)
		text = ""
	} else if !exists {
		text = ""
	}
	settingsMu.Lock()
	settingsFilePath = path
	settingsCacheText = text
	settingsMu.Unlock()
	return path
}

func ensureSettingsTemplate(path string) error {
	if _, err := os.Stat(path); err == nil {
		return nil
	}
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
	if err != nil {
		if os.IsExist(err) {
			return nil
		}
		return err
	}
	_, werr := f.WriteString(settingsTemplateCRLF)
	cerr := f.Close()
	if werr != nil {
		return werr
	}
	return cerr
}

func decodeSettingsText(data []byte) string {
	if len(data) >= 2 && data[0] == 0xFF && data[1] == 0xFE {
		units := make([]uint16, 0, (len(data)-2)/2)
		for i := 2; i+1 < len(data); i += 2 {
			units = append(units, uint16(data[i])|uint16(data[i+1])<<8)
		}
		return string(utf16.Decode(units))
	}
	if len(data) >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF {
		data = data[3:]
	}
	return string(data)
}

func readSettingsFile(path string) (string, bool, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		if os.IsNotExist(err) {
			return "", false, nil
		}
		return "", false, err
	}
	return decodeSettingsText(data), true, nil
}

func writeSettingsFileAtomic(path, text string) error {
	if err := ensureDir(filepath.Dir(path)); err != nil {
		return err
	}
	tmp := path + ".tmp"
	if err := os.WriteFile(tmp, []byte(text), 0o644); err != nil {
		return err
	}
	if err := os.Rename(tmp, path); err != nil {
		_ = os.Remove(tmp)
		return err
	}
	return nil
}

// settingsFilePathSnapshot returns the settings.ini path currently configured.
func settingsFilePathSnapshot() string {
	settingsMu.RLock()
	path := settingsFilePath
	settingsMu.RUnlock()
	return path
}

func settingsSnapshot() string {
	settingsMu.RLock()
	text := settingsCacheText
	settingsMu.RUnlock()
	return text
}

// settingString returns the first value for key in section (case-blind), or
// def when the key is absent. Values are trimmed like the INI reader.
func settingString(section, key, def string) string {
	if value, ok := lookupSetting(settingsSnapshot(), section, key); ok {
		return value
	}
	return def
}

func parseSettingBool(value string) bool {
	switch strings.ToLower(trimIni(value)) {
	case "1", "on", "true", "yes":
		return true
	}
	return false
}

// settingBool returns parseSettingBool of the key's value, or def when absent.
func settingBool(section, key string, def bool) bool {
	value, ok := lookupSetting(settingsSnapshot(), section, key)
	if !ok {
		return def
	}
	return parseSettingBool(value)
}

// setSetting writes key=value into section, preserving comments and unknown
// keys, then notifies onSettingsReload listeners.
func setSetting(section, key, value string) error {
	settingsMu.RLock()
	path := settingsFilePath
	settingsMu.RUnlock()
	if path == "" {
		return errors.New("settings path is not configured")
	}
	text, exists, err := readSettingsFile(path)
	if err != nil {
		return err
	}
	if !exists {
		text = settingsSnapshot()
	}
	lines := splitIniLines(text)
	iniSetSectionKey(&lines, section, key, value)
	updated := joinIniLines(lines)
	if err := writeSettingsFileAtomic(path, updated); err != nil {
		return err
	}
	settingsMu.Lock()
	settingsCacheText = updated
	settingsMu.Unlock()
	notifySettingsReload()
	return nil
}

// settingSection returns the non-empty key=value entries of a section, in file order.
func settingSection(section string) [][2]string {
	return iniEntries(settingsSnapshot(), section)
}

// settingSectionText returns the raw lines of a section joined by newlines.
func settingSectionText(section string) string {
	return strings.Join(iniSectionLines(settingsSnapshot(), section), "\n")
}

// onSettingsReload registers fn to run after the settings file is reloaded or
// written through setSetting. It runs on the caller's goroutine.
func onSettingsReload(fn func()) {
	settingsMu.Lock()
	settingsReloadHooks = append(settingsReloadHooks, fn)
	settingsMu.Unlock()
}

func notifySettingsReload() {
	settingsMu.RLock()
	hooks := append([]func(){}, settingsReloadHooks...)
	settingsMu.RUnlock()
	for _, fn := range hooks {
		func() {
			defer func() {
				if r := recover(); r != nil {
					log.Printf("settings reload hook: %v", r)
				}
			}()
			fn()
		}()
	}
}

// reloadSettingsFile rereads settings.ini into the cache and notifies listeners.
func reloadSettingsFile() {
	settingsMu.RLock()
	path := settingsFilePath
	settingsMu.RUnlock()
	if path != "" {
		text, exists, err := readSettingsFile(path)
		if err != nil {
			log.Print(err)
		} else {
			if !exists {
				text = ""
			}
			settingsMu.Lock()
			settingsCacheText = text
			settingsMu.Unlock()
		}
	}
	notifySettingsReload()
}

// ---- INI text helpers (ported from backup.h) ----

func trimIni(s string) string { return strings.Trim(s, " \t\r\n") }

func splitIniLines(text string) []string {
	var lines []string
	start, i := 0, 0
	for i < len(text) {
		if text[i] == '\r' || text[i] == '\n' {
			lines = append(lines, text[start:i])
			if text[i] == '\r' && i+1 < len(text) && text[i+1] == '\n' {
				i++
			}
			i++
			start = i
		} else {
			i++
		}
	}
	if start < len(text) {
		lines = append(lines, text[start:])
	}
	return lines
}

func joinIniLines(lines []string) string {
	var b strings.Builder
	for _, line := range lines {
		b.WriteString(line)
		b.WriteString("\r\n")
	}
	return b.String()
}

func iniCommentOrBlank(line string) bool {
	t := trimIni(line)
	return t == "" || t[0] == ';' || t[0] == '#'
}

func iniKeyValue(line string) (key, value string, ok bool) {
	if iniCommentOrBlank(line) {
		return "", "", false
	}
	eq := strings.IndexByte(line, '=')
	if eq < 0 {
		return "", "", false
	}
	key = trimIni(line[:eq])
	value = trimIni(line[eq+1:])
	return key, value, key != ""
}

func iniSectionHeader(line string) (string, bool) {
	t := trimIni(line)
	if len(t) >= 2 && t[0] == '[' && t[len(t)-1] == ']' {
		return trimIni(t[1 : len(t)-1]), true
	}
	return "", false
}

func lookupSetting(text, section, key string) (string, bool) {
	in := false
	for _, line := range splitIniLines(text) {
		if name, ok := iniSectionHeader(line); ok {
			in = strings.EqualFold(name, section)
			continue
		}
		if !in {
			continue
		}
		if k, v, ok := iniKeyValue(line); ok && strings.EqualFold(k, key) {
			return v, true
		}
	}
	return "", false
}

func iniEntries(text, section string) [][2]string {
	var entries [][2]string
	in := false
	for _, line := range splitIniLines(text) {
		if name, ok := iniSectionHeader(line); ok {
			in = strings.EqualFold(name, section)
			continue
		}
		if !in {
			continue
		}
		if k, v, ok := iniKeyValue(line); ok && v != "" {
			entries = append(entries, [2]string{k, v})
		}
	}
	return entries
}

func iniSectionLines(text, section string) []string {
	var lines []string
	in := false
	for _, line := range splitIniLines(text) {
		if name, ok := iniSectionHeader(line); ok {
			in = strings.EqualFold(name, section)
			continue
		}
		if in {
			lines = append(lines, line)
		}
	}
	return lines
}

func iniSetSectionKey(lines *[]string, sectionName, key, value string) {
	ls := *lines
	header, end := -1, len(ls)
	for i, line := range ls {
		if name, ok := iniSectionHeader(line); ok {
			if header != -1 {
				end = i
				break
			}
			if strings.EqualFold(name, sectionName) {
				header = i
			}
		}
	}
	if header == -1 {
		if len(ls) > 0 && trimIni(ls[len(ls)-1]) != "" {
			ls = append(ls, "")
		}
		ls = append(ls, "["+sectionName+"]", key+"="+value)
		*lines = ls
		return
	}
	for i := header + 1; i < end; i++ {
		if k, _, ok := iniKeyValue(ls[i]); ok && strings.EqualFold(k, key) {
			ls[i] = key + "=" + value
			*lines = ls
			return
		}
	}
	ls = append(ls, "")
	copy(ls[end+1:], ls[end:])
	ls[end] = key + "=" + value
	*lines = ls
}

// ---- Typed settings values (src/settings.h) ----

const (
	aiProviderOpenAICompatible = "openai-compatible"
	aiProviderAnthropic        = "anthropic"
)

type settingsValues struct {
	Hotkey                string
	ClipboardHotkey       string
	UninstallKey          string
	CheckUpdates          bool
	ConfirmSystemCommands bool
	SnippetKeywords       bool
	ClipboardHistory      bool
	ExtensionsEnabled     bool
	QuickActionsEnabled   bool
	CameraEnabled         bool
	MCPEnabled            bool
	DictationEnabled      bool
	DictationLanguage     string
	AIEnabled             bool
	AIProvider            string
	AIModel               string
	AIBaseURL             string
	SyncEnabled           bool
	SyncFolder            string
}

func defaultSettingsValues() settingsValues {
	return settingsValues{
		UninstallKey:          "Delete",
		ConfirmSystemCommands: true,
		ClipboardHistory:      true,
		AIProvider:            aiProviderOpenAICompatible,
	}
}

func parseAIProvider(value string) string {
	v := strings.ToLower(trimIni(value))
	if v == "anthropic" || v == "claude" {
		return aiProviderAnthropic
	}
	return aiProviderOpenAICompatible
}

func settingsAIProviderID(p string) string {
	if p == aiProviderAnthropic {
		return aiProviderAnthropic
	}
	return aiProviderOpenAICompatible
}

func normalizeSettings(v settingsValues) settingsValues {
	if v.AIProvider == "" {
		v.AIProvider = aiProviderOpenAICompatible
	}
	v.Hotkey = trimIni(v.Hotkey)
	v.ClipboardHotkey = trimIni(v.ClipboardHotkey)
	v.UninstallKey = trimIni(v.UninstallKey)
	v.DictationLanguage = trimIni(v.DictationLanguage)
	v.AIModel = trimIni(v.AIModel)
	v.AIBaseURL = trimIni(v.AIBaseURL)
	v.SyncFolder = trimIni(v.SyncFolder)
	return v
}

func loadSettingsValues(text string) settingsValues {
	v := defaultSettingsValues()
	raw := func(section, key string) (string, bool) { return lookupSetting(text, section, key) }
	str := func(section, key string) string {
		if found, ok := raw(section, key); ok {
			return trimIni(found)
		}
		return ""
	}
	flag := func(section, key string) bool {
		if found, ok := raw(section, key); ok {
			return parseSettingBool(found)
		}
		return false
	}
	v.Hotkey = str("General", "hotkey")
	v.ClipboardHotkey = str("General", "clipboardHotkey")
	if found, ok := raw("General", "uninstallKey"); ok {
		v.UninstallKey = trimIni(found)
	}
	v.CheckUpdates = flag("General", "checkUpdates")
	if found, ok := raw("General", "confirmSystemCommands"); ok {
		s := strings.ToLower(trimIni(found))
		v.ConfirmSystemCommands = s == "" || (s != "0" && s != "off" && s != "false" && s != "no")
	}
	v.SnippetKeywords = flag("General", "snippetKeywords")
	if found, ok := raw("General", "clipboardHistory"); ok {
		v.ClipboardHistory = !strings.EqualFold(trimIni(found), "off")
	}
	v.SyncEnabled = flag("General", "syncEnabled")
	v.SyncFolder = str("General", "syncFolder")
	v.ExtensionsEnabled = flag("Extensions", "enabled")
	v.QuickActionsEnabled = flag("QuickActions", "enabled")
	v.CameraEnabled = flag("Camera", "enabled")
	v.MCPEnabled = flag("MCP", "enabled")
	v.DictationEnabled = flag("Dictation", "enabled")
	v.DictationLanguage = str("Dictation", "language")
	v.AIEnabled = flag("AI", "enabled")
	if found, ok := raw("AI", "provider"); ok {
		v.AIProvider = parseAIProvider(found)
	}
	v.AIModel = str("AI", "model")
	v.AIBaseURL = str("AI", "baseUrl")
	if v.AIBaseURL == "" {
		v.AIBaseURL = str("AI", "base_url")
	}
	return v
}

// applySettingsText applies only fields that differ from original onto
// existing, keeping comments and unknown keys.
func applySettingsText(existing string, original, updated settingsValues) (string, bool) {
	before := normalizeSettings(original)
	after := normalizeSettings(updated)
	lines := splitIniLines(existing)
	changed := false
	setText := func(section, key, a, b string) {
		if a == b {
			return
		}
		iniSetSectionKey(&lines, section, key, b)
		changed = true
	}
	setFlag := func(section, key string, a, b bool) {
		if a == b {
			return
		}
		value := "0"
		if b {
			value = "1"
		}
		iniSetSectionKey(&lines, section, key, value)
		changed = true
	}
	setText("General", "hotkey", before.Hotkey, after.Hotkey)
	setText("General", "clipboardHotkey", before.ClipboardHotkey, after.ClipboardHotkey)
	setText("General", "uninstallKey", before.UninstallKey, after.UninstallKey)
	setFlag("General", "checkUpdates", before.CheckUpdates, after.CheckUpdates)
	setFlag("General", "confirmSystemCommands", before.ConfirmSystemCommands, after.ConfirmSystemCommands)
	setFlag("General", "snippetKeywords", before.SnippetKeywords, after.SnippetKeywords)
	if before.ClipboardHistory != after.ClipboardHistory {
		value := "off"
		if after.ClipboardHistory {
			value = "on"
		}
		iniSetSectionKey(&lines, "General", "clipboardHistory", value)
		changed = true
	}
	setFlag("General", "syncEnabled", before.SyncEnabled, after.SyncEnabled)
	setText("General", "syncFolder", before.SyncFolder, after.SyncFolder)
	setFlag("Extensions", "enabled", before.ExtensionsEnabled, after.ExtensionsEnabled)
	setFlag("QuickActions", "enabled", before.QuickActionsEnabled, after.QuickActionsEnabled)
	setFlag("Camera", "enabled", before.CameraEnabled, after.CameraEnabled)
	setFlag("MCP", "enabled", before.MCPEnabled, after.MCPEnabled)
	setFlag("Dictation", "enabled", before.DictationEnabled, after.DictationEnabled)
	setText("Dictation", "language", before.DictationLanguage, after.DictationLanguage)
	setFlag("AI", "enabled", before.AIEnabled, after.AIEnabled)
	if before.AIProvider != after.AIProvider {
		iniSetSectionKey(&lines, "AI", "provider", settingsAIProviderID(after.AIProvider))
		changed = true
	}
	setText("AI", "model", before.AIModel, after.AIModel)
	baseKey := "baseUrl"
	if _, ok := lookupSetting(existing, "AI", "baseUrl"); !ok {
		if _, legacy := lookupSetting(existing, "AI", "base_url"); legacy {
			baseKey = "base_url"
		}
	}
	setText("AI", baseKey, before.AIBaseURL, after.AIBaseURL)
	if !changed {
		return existing, false
	}
	return joinIniLines(lines), true
}

type settingsIssues struct {
	Hotkey          string
	ClipboardHotkey string
	UninstallKey    string
	AIBaseURL       string
}

func (i settingsIssues) ok() bool {
	return i.Hotkey == "" && i.ClipboardHotkey == "" && i.UninstallKey == "" && i.AIBaseURL == ""
}

func validateSettings(values settingsValues) settingsIssues {
	v := normalizeSettings(values)
	var issues settingsIssues
	var launcher, clipboard hotkey
	hasLauncher, hasClipboard := false, false
	if v.Hotkey != "" {
		if k, ok := parseHotkey(v.Hotkey); ok {
			launcher, hasLauncher = k, true
		} else if !winOnly(v.Hotkey) {
			issues.Hotkey = "Not a hotkey NanoCast can read."
		}
	}
	if v.ClipboardHotkey != "" {
		if k, ok := parseHotkey(v.ClipboardHotkey); ok {
			clipboard, hasClipboard = k, true
		} else {
			issues.ClipboardHotkey = "Not a hotkey NanoCast can read."
		}
	}
	if v.ClipboardHistory && hasLauncher && hasClipboard &&
		launcher.Mods == clipboard.Mods && launcher.VK == clipboard.VK {
		issues.Hotkey = "Already used by Clipboard History."
		issues.ClipboardHotkey = "Already used by the launcher hotkey."
	}
	if v.UninstallKey != "" {
		if _, ok := parseHotkey(v.UninstallKey); !ok {
			issues.UninstallKey = "Not a key NanoCast can read."
		}
	}
	if v.AIBaseURL != "" {
		issues.AIBaseURL = validateProviderBaseURL(v.AIBaseURL)
	}
	return issues
}

func validateProviderBaseURL(raw string) string {
	const invalid = "Enter a valid provider base URL."
	if raw == "" || len(raw) >= 4096 {
		return invalid
	}
	u, err := url.Parse(raw)
	if err != nil || u.Host == "" || u.Hostname() == "" {
		return invalid
	}
	scheme := strings.ToLower(u.Scheme)
	if scheme != "http" && scheme != "https" {
		return invalid
	}
	if scheme != "https" && !isLoopbackHost(u.Hostname()) {
		return "Remote AI providers require an HTTPS base URL."
	}
	return ""
}

func isLoopbackHost(host string) bool {
	return strings.EqualFold(host, "localhost") || host == "127.0.0.1" || host == "::1"
}
