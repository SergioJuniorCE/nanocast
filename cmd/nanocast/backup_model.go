package main

// Upstream .tinycast bundle mapping, parsing, patch application and disk
// gather/restore. Port of the C++ backup.h model and mapping layers.

import (
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"time"
)

func timeFromUnix(sec int64) time.Time { return time.Unix(sec, 0) }

func bkSortedKeys(m map[string]bkJSON) []string {
	keys := make([]string, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	return keys
}

// ---- Hotkeys ----

const (
	bkModCtrl  uint32 = 1
	bkModAlt   uint32 = 2
	bkModShift uint32 = 4
	bkModWin   uint32 = 8
)

type bkHotkey struct {
	mods uint32
	vk   uint32
}

var bkNamedKeys = map[string]uint32{
	"space": 0x20, "tab": 0x09, "enter": 0x0D, "esc": 0x1B, "backspace": 0x08,
	"insert": 0x2D, "delete": 0x2E, "home": 0x24, "end": 0x23, "pageup": 0x21,
	"pagedown": 0x22, "up": 0x26, "down": 0x28, "left": 0x25, "right": 0x27,
}

var bkPunctKeys = map[rune]uint32{
	'=': 0xBB, '+': 0xBB, '-': 0xBD, '_': 0xBD, ']': 0xDD, '}': 0xDD,
	'[': 0xDB, '{': 0xDB, '\'': 0xDE, '"': 0xDE, ';': 0xBA, ':': 0xBA,
	'\\': 0xDC, '|': 0xDC, ',': 0xBC, '<': 0xBC, '/': 0xBF, '?': 0xBF,
	'.': 0xBE, '>': 0xBE, '`': 0xC0, '~': 0xC0,
}

func bkParseHotkey(text string) (bkHotkey, bool) {
	var key bkHotkey
	start := 0
	for start <= len(text) {
		plus := -1
		for i := start + 1; i < len(text); i++ {
			if text[i] == '+' {
				plus = i
				break
			}
		}
		if plus < 0 {
			plus = len(text)
		}
		part := text[start:plus]
		start = plus + 1
		part = strings.Trim(part, " \t")
		if part == "" {
			return bkHotkey{}, false
		}
		part = strings.ToLower(part)
		if m, ok := map[string]uint32{"ctrl": bkModCtrl, "control": bkModCtrl, "alt": bkModAlt, "shift": bkModShift, "win": bkModWin}[part]; ok {
			key.mods |= m
			continue
		}
		var vk uint32
		if v, ok := bkNamedKeys[part]; ok {
			vk = v
		} else if len(part) == 1 && ((part[0] >= 'a' && part[0] <= 'z') || (part[0] >= '0' && part[0] <= '9')) {
			vk = uint32(part[0] - 32)
			if part[0] >= '0' && part[0] <= '9' {
				vk = uint32(part[0])
			}
		} else if len(part) >= 2 && len(part) <= 3 && part[0] == 'f' {
			if n := bkAtoiStrict(part[1:]); n >= 1 && n <= 24 && fmt.Sprintf("%d", n) == part[1:] {
				vk = 0x70 + uint32(n) - 1
			}
		} else if len(part) == 1 {
			r := rune(part[0])
			if v, ok := bkPunctKeys[r]; ok {
				vk = v
			}
		}
		if vk == 0 {
			return bkHotkey{}, false
		}
		if key.vk != 0 {
			return bkHotkey{}, false
		}
		key.vk = vk
	}
	if key.vk == 0 {
		return bkHotkey{}, false
	}
	return key, true
}

func bkAtoiStrict(s string) int {
	if s == "" {
		return -1
	}
	v := 0
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return -1
		}
		v = v*10 + int(s[i]-'0')
		if v > 1<<30 {
			return -1
		}
	}
	return v
}

type bkCarbonKey struct {
	carbon int
	vk     uint32
	name   string
}

var bkCarbonKeys = []bkCarbonKey{
	{0x00, 'A', ""}, {0x01, 'S', ""}, {0x02, 'D', ""}, {0x03, 'F', ""},
	{0x04, 'H', ""}, {0x05, 'G', ""}, {0x06, 'Z', ""}, {0x07, 'X', ""},
	{0x08, 'C', ""}, {0x09, 'V', ""}, {0x0B, 'B', ""}, {0x0C, 'Q', ""},
	{0x0D, 'W', ""}, {0x0E, 'E', ""}, {0x0F, 'R', ""}, {0x10, 'Y', ""},
	{0x11, 'T', ""}, {0x12, '1', ""}, {0x13, '2', ""}, {0x14, '3', ""},
	{0x15, '4', ""}, {0x16, '6', ""}, {0x17, '5', ""}, {0x19, '9', ""},
	{0x1A, '7', ""}, {0x1C, '8', ""}, {0x1D, '0', ""}, {0x1F, 'O', ""},
	{0x20, 'U', ""}, {0x22, 'I', ""}, {0x23, 'P', ""}, {0x25, 'L', ""},
	{0x26, 'J', ""}, {0x28, 'K', ""}, {0x2D, 'N', ""}, {0x2E, 'M', ""},
	{0x24, 0x0D, "Enter"}, {0x30, 0x09, "Tab"}, {0x31, 0x20, "Space"},
	{0x33, 0x08, "Backspace"}, {0x35, 0x1B, "Esc"}, {0x72, 0x2D, "Insert"},
	{0x73, 0x24, "Home"}, {0x74, 0x21, "PageUp"}, {0x75, 0x2E, "Delete"},
	{0x77, 0x23, "End"}, {0x79, 0x22, "PageDown"}, {0x7B, 0x25, "Left"},
	{0x7C, 0x27, "Right"}, {0x7D, 0x28, "Down"}, {0x7E, 0x26, "Up"},
	{0x18, 0xBB, "="}, {0x1B, 0xBD, "-"}, {0x1E, 0xDD, "]"},
	{0x21, 0xDB, "["}, {0x27, 0xDE, "'"}, {0x29, 0xBA, ";"},
	{0x2A, 0xDC, "\\"}, {0x2B, 0xBC, ","}, {0x2C, 0xBF, "/"},
	{0x2F, 0xBE, "."}, {0x32, 0xC0, "`"},
	{0x7A, 0x70, "F1"}, {0x78, 0x71, "F2"}, {0x63, 0x72, "F3"}, {0x76, 0x73, "F4"},
	{0x60, 0x74, "F5"}, {0x61, 0x75, "F6"}, {0x62, 0x76, "F7"}, {0x64, 0x77, "F8"},
	{0x65, 0x78, "F9"}, {0x6D, 0x79, "F10"}, {0x67, 0x7A, "F11"}, {0x6F, 0x7B, "F12"},
	{0x69, 0x7C, "F13"}, {0x6B, 0x7D, "F14"}, {0x71, 0x7E, "F15"}, {0x6A, 0x7F, "F16"},
	{0x40, 0x80, "F17"}, {0x4F, 0x81, "F18"}, {0x50, 0x82, "F19"}, {0x5A, 0x83, "F20"},
}

const (
	bkCarbonShift   = 0x0200
	bkCarbonOption  = 0x0800
	bkCarbonControl = 0x1000
	bkCarbonCommand = 0x0100
)

func bkCarbonFromWindowsKey(vk uint32) (int, bool) {
	for _, k := range bkCarbonKeys {
		if k.vk == vk {
			return k.carbon, true
		}
	}
	return 0, false
}

func bkWindowsKeyFromCarbon(carbon int) (uint32, string, bool) {
	for _, k := range bkCarbonKeys {
		if k.carbon == carbon {
			if k.name != "" {
				return k.vk, k.name, true
			}
			return k.vk, string(rune(k.vk)), true
		}
	}
	return 0, "", false
}

func bkBindingFromWindowsText(text string) (int, int, bool) {
	key, ok := bkParseHotkey(text)
	if !ok {
		return 0, 0, false
	}
	carbonKey, ok := bkCarbonFromWindowsKey(key.vk)
	if !ok {
		return 0, 0, false
	}
	mods := 0
	if key.mods&bkModCtrl != 0 {
		mods |= bkCarbonControl
	}
	if key.mods&bkModAlt != 0 {
		mods |= bkCarbonOption
	}
	if key.mods&bkModShift != 0 {
		mods |= bkCarbonShift
	}
	if key.mods&bkModWin != 0 {
		mods |= bkCarbonCommand
	}
	return carbonKey, mods, true
}

func bkWindowsTextFromBinding(carbonKey, carbonMods int) string {
	if carbonMods & ^(bkCarbonShift|bkCarbonOption|bkCarbonControl|bkCarbonCommand) != 0 {
		return ""
	}
	vk, keyText, ok := bkWindowsKeyFromCarbon(carbonKey)
	if !ok || vk == 0 {
		return ""
	}
	var out string
	add := func(on bool, name string) {
		if !on {
			return
		}
		if out != "" {
			out += "+"
		}
		out += name
	}
	add(carbonMods&bkCarbonControl != 0, "Ctrl")
	add(carbonMods&bkCarbonOption != 0, "Alt")
	add(carbonMods&bkCarbonShift != 0, "Shift")
	add(carbonMods&bkCarbonCommand != 0, "Win")
	if out != "" {
		out += "+"
	}
	out += keyText
	if _, ok := bkParseHotkey(out); !ok {
		return ""
	}
	return out
}

func bkComposerHotkeyJSON(carbonKey, carbonMods int) bkJSON {
	inner := bkJSONObjV()
	inner.set("carbonKeyCode", bkJSONIntV(int64(carbonKey)))
	inner.set("carbonModifiers", bkJSONIntV(int64(carbonMods)))
	one := bkJSONObjV()
	one.set("_0", inner)
	combo := bkJSONObjV()
	combo.set("combo", one)
	return combo
}

func bkBindingFromJSON(binding *bkJSON) (int, int, bool) {
	if binding == nil || binding.kind != bkJSONObject {
		return 0, 0, false
	}
	combo := binding.get("combo")
	if combo == nil || combo.kind != bkJSONObject {
		return 0, 0, false
	}
	zero := combo.get("_0")
	if zero == nil || zero.kind != bkJSONObject {
		return 0, 0, false
	}
	k := zero.get("carbonKeyCode")
	m := zero.get("carbonModifiers")
	if k == nil || m == nil || k.kind != bkJSONNumber || m.kind != bkJSONNumber {
		return 0, 0, false
	}
	return int(k.i()), int(m.i()), true
}

func bkUpstreamCommandForWindows(id string) (string, bool) {
	switch id {
	case "nanocast:clipboard":
		return "command:clipboard-history", true
	case "nanocast:snippets":
		return "command:search-snippets", true
	case "nanocast:emoji":
		return "command:search-emoji", true
	case "nanocast:files":
		return "command:search-files", true
	case "nanocast:window":
		return "command:switch-windows", true
	}
	return "", false
}

func bkWintersTargetForUpstreamCommand(id string) (string, bool) {
	if strings.HasPrefix(id, "nanocast:") {
		return id, true
	}
	switch id {
	case "command:clipboard-history":
		return "nanocast:clipboard", true
	case "command:search-snippets":
		return "nanocast:snippets", true
	case "command:search-emoji":
		return "nanocast:emoji", true
	case "command:search-files":
		return "nanocast:files", true
	case "command:switch-windows":
		return "nanocast:window", true
	}
	return "", false
}

var bkSystemPairs = [][2]string{
	{"nanocast:lock-screen", "lock-screen"},
	{"nanocast:sleep", "sleep"},
	{"nanocast:shut-down", "shut-down"},
	{"nanocast:restart", "restart"},
	{"nanocast:sign-out", "log-out"},
	{"nanocast:empty-recycle-bin", "empty-trash"},
	{"nanocast:show-desktop", "show-desktop"},
	{"nanocast:toggle-mute", "toggle-mute"},
	{"nanocast:volume-up", "volume-up"},
	{"nanocast:volume-down", "volume-down"},
	{"nanocast:toggle-dark-mode", "toggle-system-appearance"},
	{"nanocast:turn-off-display", "sleep-displays"},
}

func bkUpstreamSystemForWindows(id string) (string, bool) {
	for _, p := range bkSystemPairs {
		if p[0] == id {
			return p[1], true
		}
	}
	return "", false
}

func bkWintersSystemForUpstream(id string) (string, bool) {
	for _, p := range bkSystemPairs {
		if p[1] == id {
			return p[0], true
		}
	}
	return "", false
}

var bkWindowIDs = []string{
	"left-half", "right-half", "top-half", "bottom-half", "top-left-quarter",
	"top-right-quarter", "bottom-left-quarter", "bottom-right-quarter",
	"first-third", "center-third", "last-third", "maximize", "almost-maximize",
	"center", "reasonable-size", "next-display", "previous-display", "restore",
}

func bkUpstreamWindowForWindows(id string) (string, bool) {
	for _, up := range bkWindowIDs {
		if id == "nanocast:window-"+up {
			return up, true
		}
	}
	return "", false
}

func bkWintersWindowForUpstream(id string) (string, bool) {
	for _, win := range bkWindowIDs {
		if id == win {
			return "nanocast:window-" + win, true
		}
	}
	return "", false
}

// ---- Model ----

type bkAlias struct {
	name   string
	target string
}

type bkNoteFile struct {
	name  string
	data  string
	mtime int64
}

type bkModel struct {
	hotkey           string
	clipboardHotkey  string
	clipboardHistory bool
	aliases          []bkAlias
	favorites        []string
	quicklinks       [][2]string
	commands         []bkCommand
	hotkeys          [][2]string
	snippets         []bkSnippet
	ranking          map[string]bkRankVisit
	clips            bkClipHistory
	images           map[string][]byte
	notes            []bkNoteFile
}

type bkManifest struct {
	format     int
	appVersion string
	createdAt  float64
	counts     map[string]int64
}

func (m *bkManifest) has(category string) bool {
	_, ok := m.counts[category]
	return ok
}

func (m *bkManifest) count(category string) int64 { return m.counts[category] }

type bkExportSummary struct {
	manifest       bkManifest
	missingImages  int
	missingTexts   int
	skippedHotkeys int
}

type bkCounts struct {
	imported int
	skipped  int
}

type bkSummary struct {
	quicklinks, snippets, aliases, favorites, hotkeys, clipboard bkCounts
	settingsChanged, snippetsChanged, clipboardChanged           bool
}

type bkClipImport struct {
	entry bkClipEntry
	png   []byte
}

type bkPatch struct {
	hotkey           *string
	clipboardHotkey  *string
	clipboardHistory *bool
	aliases          *[]bkAlias
	favorites        *[]string
	quicklinks       *[][2]string
	commands         *[]bkCommand
	hotkeyLines      *[][2]string
	snippets         []bkSnippet
	clips            []bkClipImport
	notes            []bkNoteFile
	ranking          *map[string]bkRankVisit
	hasRanking       bool
}

type bkImportSummary struct {
	settingsFields     int
	hotkeys            int
	favorites          int
	aliases            int
	pinnedEmoji        int
	hiddenItems        int
	quicklinks         int
	customCommands     int
	clipboard          int
	snippets           int
	notes              int
	learning           int
	ignoredSettings    int
	ignoredHotkeys     int
	ignoredCommands    int
	ignoredSnippets    int
	ignoredNotes       int
	ignoredWindowItems int
	ignoredLearning    int
	missingImages      int
	skippedClips       int
	duplicateHotkeys   int
	problems           []string
}

type bkPreparedRestore struct {
	bundle   bkBundle
	patch    bkPatch
	summary  bkImportSummary
	manifest bkManifest
}

func bkUUIDFor(prefix, name string) string {
	h := bkHashBytes([]byte(prefix + name))
	if len(h) < 32 {
		return ""
	}
	return h[0:8] + "-" + h[8:12] + "-4" + h[13:16] + "-a" + h[17:20] + "-" + h[20:32]
}

func bkSettingsDataJSON(model *bkModel) bkJSON {
	j := bkJSONObjV()
	j.set("clipboardEnabled", bkJSONBoolV(model.clipboardHistory))
	return j
}

// ---- Bundle composition ----

func bkBuildBundle(model *bkModel, appVersion string, now float64, bundle bkBundle, summary *bkExportSummary) bool {
	clear(bundle)
	*summary = bkExportSummary{}
	counts := map[string]int64{}

	quicklinkIDs := map[string]string{}
	quicklinks := bkJSON{kind: bkJSONArray}
	for _, q := range model.quicklinks {
		name, target := q[0], q[1]
		id := bkUUIDFor("quicklink:", name)
		quicklinkIDs[name] = id
		item := bkJSONObjV()
		item.set("createdAt", bkJSONNumV(now-bkAppleRef))
		item.set("id", bkJSONStr(id))
		item.set("isEnabled", bkJSONBoolV(true))
		item.set("link", bkJSONStr(target))
		item.set("name", bkJSONStr(name))
		item.set("showsInRootSearch", bkJSONBoolV(true))
		quicklinks.arr = append(quicklinks.arr, item)
	}
	quicklinkHotkeys := map[string]bkJSON{}
	commandHotkeys := map[string]bkJSON{}
	commandHotkeyMap := map[string]bkJSON{}
	appHotkeyMap := map[string]bkJSON{}
	systemHotkeyMap := map[string]bkJSON{}
	windowHotkeyMap := map[string]bkJSON{}
	var togglePalette bkJSON
	hasToggle := false
	hasClipboardHotkey := false
	commandIDs := map[string]string{}
	for _, c := range model.commands {
		commandIDs[c.name] = bkUUIDFor("command:", c.name)
	}
	addBinding := func(hotkeyText, target string, ok *bool) bool {
		ck, cm, valid := bkBindingFromWindowsText(hotkeyText)
		if !valid {
			summary.skippedHotkeys++
			*ok = false
			return false
		}
		binding := bkComposerHotkeyJSON(ck, cm)
		if strings.HasPrefix(target, "quicklink:") {
			name := target[len("quicklink:"):]
			id, exists := quicklinkIDs[name]
			if !exists {
				summary.skippedHotkeys++
				return false
			}
			quicklinkHotkeys[id] = binding
			*ok = true
			return true
		}
		if strings.HasPrefix(target, "command:") {
			name := target[len("command:"):]
			id, exists := commandIDs[name]
			if !exists {
				summary.skippedHotkeys++
				return false
			}
			commandHotkeys[id] = binding
			*ok = true
			return true
		}
		if strings.HasPrefix(target, "nanocast:") {
			if sys, exists := bkUpstreamSystemForWindows(target); exists {
				systemHotkeyMap[sys] = binding
			} else if win, exists := bkUpstreamWindowForWindows(target); exists {
				windowHotkeyMap[win] = binding
			} else if cmd, exists := bkUpstreamCommandForWindows(target); exists {
				commandHotkeyMap[cmd] = binding
			} else {
				commandHotkeyMap[target] = binding
			}
			*ok = true
			return true
		}
		appHotkeyMap[target] = binding
		*ok = true
		return true
	}
	if model.hotkey != "" {
		if ck, cm, ok := bkBindingFromWindowsText(model.hotkey); ok {
			togglePalette = bkComposerHotkeyJSON(ck, cm)
			hasToggle = true
		} else {
			summary.skippedHotkeys++
		}
	}
	if model.clipboardHotkey != "" {
		if ck, cm, ok := bkBindingFromWindowsText(model.clipboardHotkey); ok {
			commandHotkeyMap["command:clipboard-history"] = bkComposerHotkeyJSON(ck, cm)
			hasClipboardHotkey = true
		} else {
			summary.skippedHotkeys++
		}
	}
	for _, hk := range model.hotkeys {
		ok := false
		addBinding(hk[0], hk[1], &ok)
	}
	_ = hasClipboardHotkey

	// settings.json
	{
		j := bkJSONObjV()
		hotkeys := bkJSONObjV()
		if hasToggle {
			hotkeys.set("togglePalette", togglePalette)
		}
		if len(commandHotkeyMap) > 0 {
			o := bkJSONObjV()
			for k, v := range commandHotkeyMap {
				o.set(k, v)
			}
			hotkeys.set("commands", o)
		}
		if len(appHotkeyMap) > 0 {
			o := bkJSONObjV()
			for k, v := range appHotkeyMap {
				o.set(k, v)
			}
			hotkeys.set("apps", o)
		}
		if len(systemHotkeyMap) > 0 {
			o := bkJSONObjV()
			for k, v := range systemHotkeyMap {
				o.set(k, v)
			}
			hotkeys.set("systemActions", o)
		}
		if len(windowHotkeyMap) > 0 {
			o := bkJSONObjV()
			for k, v := range windowHotkeyMap {
				o.set(k, v)
			}
			hotkeys.set("windowCommands", o)
		}
		favorites := bkJSON{kind: bkJSONArray}
		for _, fav := range model.favorites {
			favorites.arr = append(favorites.arr, bkJSONStr(fav))
		}
		j.set("favoriteApps", favorites)
		j.set("hiddenLauncherItems", bkJSON{kind: bkJSONArray})
		j.set("hiddenLauncherKinds", bkJSON{kind: bkJSONArray})
		j.set("hotkeys", hotkeys)
		aliases := bkJSONObjV()
		for _, a := range model.aliases {
			if _, exists := aliases.obj[a.name]; !exists {
				aliases.set(a.name, bkJSONStr(a.target))
			}
		}
		j.set("launcherAliases", aliases)
		j.set("pinnedEmoji", bkJSON{kind: bkJSONArray})
		j.set("settings", bkSettingsDataJSON(model))
		bundle["settings.json"] = bkBundleFile{data: bkDumpJSON(j, true) + "\n"}
		counts["configuration"] = 1
	}
	// quicklinks.json
	{
		j := bkJSONObjV()
		qh := bkJSONObjV()
		qmap := bkJSONObjV()
		for k, v := range quicklinkHotkeys {
			qmap.set(k, v)
		}
		qh.set("quicklinks", qmap)
		j.set("hotkeys", qh)
		j.set("quicklinks", quicklinks)
		bundle["quicklinks.json"] = bkBundleFile{data: bkDumpJSON(j, true) + "\n"}
		counts["quicklinks"] = int64(len(model.quicklinks))
	}
	// custom-commands.json
	{
		j := bkJSONObjV()
		commands := bkJSON{kind: bkJSONArray}
		for _, c := range model.commands {
			o := bkJSONObjV()
			o.set("arguments", bkJSON{kind: bkJSONArray})
			o.set("command", bkJSONStr(bkCommandText(c.line)))
			o.set("id", bkJSONStr(commandIDs[c.name]))
			o.set("isEnabled", bkJSONBoolV(true))
			o.set("loadsShellEnvironment", bkJSONBoolV(false))
			o.set("name", bkJSONStr(c.name))
			o.set("requiresConfirmation", bkJSONBoolV(false))
			o.set("showsConfirmation", bkJSONBoolV(false))
			o.set("showsInRootSearch", bkJSONBoolV(true))
			o.set("showsOutput", bkJSONBoolV(bkShowsOutput(c.line)))
			commands.arr = append(commands.arr, o)
		}
		j.set("customCommands", commands)
		ch := bkJSONObjV()
		cmap := bkJSONObjV()
		for k, v := range commandHotkeys {
			cmap.set(k, v)
		}
		ch.set("customCommands", cmap)
		j.set("hotkeys", ch)
		bundle["custom-commands.json"] = bkBundleFile{data: bkDumpJSON(j, true) + "\n"}
		counts["customCommands"] = int64(len(model.commands))
	}
	// window-management.json
	{
		j := bkJSONObjV()
		j.set("customWindowSizes", bkJSON{kind: bkJSONArray})
		j.set("hotkeys", bkJSONObjV())
		j.set("windowLayouts", bkJSON{kind: bkJSONArray})
		j.set("windowRooms", bkJSON{kind: bkJSONArray})
		bundle["window-management.json"] = bkBundleFile{data: bkDumpJSON(j, true) + "\n"}
		counts["windowManagement"] = 0
	}
	// snippets/<slug>.md
	{
		used := map[string]bool{}
		written := int64(0)
		for _, snippet := range model.snippets {
			base := bkSnippetSlug(snippet.name)
			name := base + ".md"
			for suffix := 2; used[name]; suffix++ {
				name = fmt.Sprintf("%s-%d.md", base, suffix)
			}
			used[name] = true
			bundle["snippets/"+name] = bkBundleFile{data: bkSerializeSnippetMarkdown(snippet)}
			written++
		}
		counts["snippets"] = written
	}
	// notes/<name>.md
	{
		written := int64(0)
		for _, note := range model.notes {
			name := note.name
			if len(name) < 4 || strings.ContainsRune(name, '/') || !strings.EqualFold(name[len(name)-3:], ".md") {
				continue
			}
			name = name[:len(name)-3] + ".md"
			if !bkSafeArchivePath(name, false) {
				continue
			}
			bundle["notes/"+name] = bkBundleFile{data: note.data, mtime: note.mtime}
			written++
		}
		counts["notes"] = written
	}
	// clipboard/items.jsonl + clipboard/images/*.png
	{
		var lines strings.Builder
		written := int64(0)
		missing := 0
		missingText := 0
		writeItem := func(item bkJSON) {
			lines.WriteString(bkDumpJSON(item, false))
			lines.WriteByte('\n')
			written++
		}
		base := func(e *bkClipEntry) bkJSON {
			o := bkJSONObjV()
			o.set("createdAt", bkJSONStr(bkIsoTime(e.copiedAt)))
			if e.isPinned() {
				o.set("pinnedAt", bkJSONStr(bkIsoTime(e.pinnedAt)))
			}
			return o
		}
		for i := len(model.clips.entries) - 1; i >= 0; i-- {
			e := &model.clips.entries[i]
			switch e.kind {
			case bkClipText:
				text, ok := model.clips.loadText(e)
				if !ok {
					missingText++
					continue
				}
				o := base(e)
				o.set("kind", bkJSONStr("text"))
				o.set("text", bkJSONStr(text))
				writeItem(o)
			case bkClipFiles:
				for _, path := range e.paths {
					o := base(e)
					o.set("kind", bkJSONStr("file"))
					o.set("text", bkJSONStr(path))
					writeItem(o)
				}
			case bkClipImage:
				img, ok := model.images[e.hash]
				if !ok || len(img) == 0 {
					missing++
					continue
				}
				name := e.hash + ".png"
				bundle["clipboard/images/"+name] = bkBundleFile{data: string(img)}
				o := base(e)
				o.set("imageName", bkJSONStr(name))
				o.set("kind", bkJSONStr("image"))
				writeItem(o)
			}
		}
		bundle["clipboard/items.jsonl"] = bkBundleFile{data: lines.String()}
		counts["clipboard"] = written
		summary.missingImages = missing
		summary.missingTexts = missingText
	}
	// learning/*
	{
		rj := bkJSONObjV()
		for key, visit := range model.ranking {
			v := bkJSONObjV()
			v.set("anchor", bkJSONStr(bkIsoTime(visit.anchor)))
			v.set("openedAt", bkJSONStr(bkIsoTime(visit.openedAt)))
			terms := bkJSON{kind: bkJSONArray}
			for _, t := range visit.terms {
				terms.arr = append(terms.arr, bkJSONStr(t))
			}
			v.set("searchTerms", terms)
			rj.set(key, v)
		}
		bundle["learning/ranking.json"] = bkBundleFile{data: bkDumpJSON(rj, true) + "\n"}
		bundle["learning/emoji.json"] = bkBundleFile{data: "[]\n"}
		bundle["learning/calculator.json"] = bkBundleFile{data: "[]\n"}
		counts["learning"] = int64(len(model.ranking))
	}
	manifest := bkJSONObjV()
	manifest.set("appVersion", bkJSONStr(appVersion))
	cmap := bkJSONObjV()
	for k, v := range counts {
		cmap.set(k, bkJSONIntV(v))
	}
	manifest.set("counts", cmap)
	manifest.set("createdAt", bkJSONStr(bkIsoTime(now)))
	manifest.set("format", bkJSONIntV(bkFormat))
	bundle["manifest.json"] = bkBundleFile{data: bkDumpJSON(manifest, true) + "\n"}
	summary.manifest = bkManifest{format: bkFormat, appVersion: appVersion, createdAt: now, counts: counts}
	return true
}

func bkReadManifest(bundle bkBundle, manifest *bkManifest, errText *string) bool {
	*manifest = bkManifest{}
	f, ok := bundle["manifest.json"]
	if !ok {
		*errText = "This file isn't a NanoCast backup, or it's damaged."
		return false
	}
	json, ok := bkParseJSON([]byte(f.data))
	if !ok || json.kind != bkJSONObject {
		*errText = "This file isn't a NanoCast backup, or it's damaged."
		return false
	}
	fmtv := json.get("format")
	if fmtv == nil || fmtv.kind != bkJSONNumber {
		*errText = "This file isn't a NanoCast backup, or it's damaged."
		return false
	}
	manifest.format = int(fmtv.i())
	if manifest.format != bkFormat {
		*errText = fmt.Sprintf("This backup was made by a different version of NanoCast (format %d, expected %d). Export again from the Mac that has your setup.", manifest.format, bkFormat)
		return false
	}
	if v := json.get("appVersion"); v != nil && v.kind == bkJSONString {
		manifest.appVersion = v.str
	}
	if d := json.get("createdAt"); d != nil && d.kind == bkJSONString {
		if t, ok := bkParseIsoTime(d.str); ok {
			manifest.createdAt = t
		}
	}
	manifest.counts = map[string]int64{}
	if counts := json.get("counts"); counts != nil && counts.kind == bkJSONObject {
		for k, v := range counts.obj {
			if v.kind == bkJSONNumber {
				manifest.counts[k] = v.i()
			}
		}
	}
	return true
}

func bkJSONWide(obj *bkJSON, key string) (string, bool) {
	if obj == nil || obj.kind != bkJSONObject {
		return "", false
	}
	v := obj.get(key)
	if v == nil || v.kind != bkJSONString {
		return "", false
	}
	return v.str, true
}

func bkJSONGetBool(obj *bkJSON, key string) (bool, bool) {
	if obj == nil || obj.kind != bkJSONObject {
		return false, false
	}
	v := obj.get(key)
	if v == nil || v.kind != bkJSONBool {
		return false, false
	}
	return v.b, true
}

// ---- Parsing a backup bundle into a patch ----

type bkHotkeyMapsResult struct {
	toggle        *string
	clipboard     *string
	extraLines    [][2]string
	quicklinkKeys map[string]string
	commandKeys   map[string]string
}

func bkParseHotkeyMaps(hotkeys *bkJSON, mode int, summary *bkImportSummary) bkHotkeyMapsResult {
	res := bkHotkeyMapsResult{quicklinkKeys: map[string]string{}, commandKeys: map[string]string{}}
	if hotkeys == nil || hotkeys.kind != bkJSONObject {
		return res
	}
	obj := hotkeys.obj
	decode := func(binding *bkJSON) (string, bool) {
		ck, cm, ok := bkBindingFromJSON(binding)
		if !ok {
			summary.ignoredHotkeys++
			return "", false
		}
		text := bkWindowsTextFromBinding(ck, cm)
		if text == "" {
			summary.ignoredHotkeys++
			return "", false
		}
		return text, true
	}
	parseMap := func(key string, fn func(id string, binding *bkJSON)) {
		it := obj[key]
		if it.kind != bkJSONObject {
			return
		}
		for _, id := range bkSortedKeys(it.obj) {
			b := it.obj[id]
			fn(id, &b)
		}
	}
	if mode == 0 {
		if it, ok := obj["togglePalette"]; ok {
			if text, ok := decode(&it); ok {
				if res.toggle != nil {
					summary.duplicateHotkeys++
				} else {
					res.toggle = &text
				}
			}
		}
		parseMap("commands", func(id string, binding *bkJSON) {
			if id == "command:clipboard-history" {
				if text, ok := decode(binding); ok {
					if res.clipboard != nil {
						summary.duplicateHotkeys++
					} else {
						res.clipboard = &text
					}
				}
				return
			}
			target, ok := bkWintersTargetForUpstreamCommand(id)
			if !ok {
				summary.ignoredHotkeys++
				return
			}
			if text, ok := decode(binding); ok {
				res.extraLines = append(res.extraLines, [2]string{text, target})
			}
		})
		parseMap("apps", func(id string, binding *bkJSON) {
			if text, ok := decode(binding); ok {
				res.extraLines = append(res.extraLines, [2]string{text, id})
			}
		})
		parseMap("systemActions", func(id string, binding *bkJSON) {
			target, ok := bkWintersSystemForUpstream(id)
			if !ok {
				summary.ignoredHotkeys++
				return
			}
			if text, ok := decode(binding); ok {
				res.extraLines = append(res.extraLines, [2]string{text, target})
			}
		})
		parseMap("windowCommands", func(id string, binding *bkJSON) {
			target, ok := bkWintersWindowForUpstream(id)
			if !ok {
				summary.ignoredHotkeys++
				return
			}
			if text, ok := decode(binding); ok {
				res.extraLines = append(res.extraLines, [2]string{text, target})
			}
		})
		parseMap("panes", func(string, *bkJSON) { summary.ignoredHotkeys++ })
	} else if mode == 1 {
		parseMap("quicklinks", func(id string, binding *bkJSON) {
			if text, ok := decode(binding); ok {
				res.quicklinkKeys[id] = text
			}
		})
	} else if mode == 2 {
		parseMap("customCommands", func(id string, binding *bkJSON) {
			if text, ok := decode(binding); ok {
				res.commandKeys[id] = text
			}
		})
	} else {
		parseMap("windowLayouts", func(string, *bkJSON) { summary.ignoredHotkeys++ })
		parseMap("windowRooms", func(string, *bkJSON) { summary.ignoredHotkeys++ })
		parseMap("customWindowSizes", func(string, *bkJSON) { summary.ignoredHotkeys++ })
	}
	return res
}

func bkHasNewline(s string) bool { return strings.ContainsAny(s, "\r\n") }

func bkParseConfiguration(bundle bkBundle, patch *bkPatch, summary *bkImportSummary) {
	file, ok := bundle["settings.json"]
	if !ok {
		return
	}
	json, ok := bkParseJSON([]byte(file.data))
	if !ok || json.kind != bkJSONObject {
		return
	}
	if settings := json.get("settings"); settings != nil && settings.kind == bkJSONObject {
		for _, key := range bkSortedKeys(settings.obj) {
			value := settings.obj[key]
			if key == "clipboardEnabled" && value.kind == bkJSONBool {
				b := value.b
				patch.clipboardHistory = &b
			} else if value.kind != bkJSONNull {
				summary.ignoredSettings++
			}
		}
	}
	if favorites := json.get("favoriteApps"); favorites != nil && favorites.kind == bkJSONArray {
		var list []string
		for _, item := range favorites.arr {
			if item.kind != bkJSONString {
				continue
			}
			value := item.str
			if value == "" || bkHasNewline(value) {
				summary.ignoredSettings++
				continue
			}
			list = append(list, value)
		}
		patch.favorites = &list
	}
	if aliases := json.get("launcherAliases"); aliases != nil && aliases.kind == bkJSONObject {
		var list []bkAlias
		for _, name := range bkSortedKeys(aliases.obj) {
			target := aliases.obj[name]
			if target.kind != bkJSONString {
				continue
			}
			n, t := name, target.str
			if n == "" || t == "" || bkHasNewline(n) || bkHasNewline(t) || strings.ContainsRune(n, '=') {
				summary.ignoredSettings++
				continue
			}
			list = append(list, bkAlias{n, t})
		}
		patch.aliases = &list
	}
	if hidden := json.get("hiddenLauncherItems"); hidden != nil && hidden.kind == bkJSONArray && len(hidden.arr) > 0 {
		summary.ignoredSettings += len(hidden.arr)
	}
	if hidden := json.get("hiddenLauncherKinds"); hidden != nil && hidden.kind == bkJSONArray && len(hidden.arr) > 0 {
		summary.ignoredSettings += len(hidden.arr)
	}
	if pinned := json.get("pinnedEmoji"); pinned != nil && pinned.kind == bkJSONArray && len(pinned.arr) > 0 {
		summary.ignoredSettings += len(pinned.arr)
	}
	res := bkParseHotkeyMaps(json.get("hotkeys"), 0, summary)
	if res.toggle != nil {
		v := *res.toggle
		patch.hotkey = &v
	}
	if res.clipboard != nil {
		v := *res.clipboard
		patch.clipboardHotkey = &v
	}
	if len(res.extraLines) > 0 {
		lines := res.extraLines
		patch.hotkeyLines = &lines
	}
}

func bkParseQuicklinks(bundle bkBundle, patch *bkPatch, summary *bkImportSummary) {
	file, ok := bundle["quicklinks.json"]
	if !ok {
		return
	}
	json, ok := bkParseJSON([]byte(file.data))
	if !ok || json.kind != bkJSONObject {
		return
	}
	idToName := map[string]string{}
	if list := json.get("quicklinks"); list != nil && list.kind == bkJSONArray {
		var links [][2]string
		for i := range list.arr {
			item := &list.arr[i]
			if item.kind != bkJSONObject {
				continue
			}
			name, okN := bkJSONWide(item, "name")
			link, okL := bkJSONWide(item, "link")
			if !okN || !okL || name == "" || link == "" {
				continue
			}
			if bkHasNewline(name) || bkHasNewline(link) || strings.ContainsRune(name, '=') {
				summary.ignoredSettings++
				continue
			}
			var id string
			if idStr, ok := bkJSONWide(item, "id"); ok && idStr != "" {
				id = idStr
			} else {
				id = bkUUIDFor("quicklink:", name)
			}
			idToName[id] = name
			enabled, has := bkJSONGetBool(item, "isEnabled")
			if has && !enabled {
				summary.ignoredSettings++
			}
			links = append(links, [2]string{name, link})
		}
		patch.quicklinks = &links
	}
	if hotkeys := json.get("hotkeys"); hotkeys != nil {
		res := bkParseHotkeyMaps(hotkeys, 1, summary)
		var lines [][2]string
		for _, id := range sortedStringKeys(res.quicklinkKeys) {
			textUtf8 := res.quicklinkKeys[id]
			name, ok := idToName[id]
			if !ok {
				summary.ignoredHotkeys++
				continue
			}
			if bkHasNewline(name) || strings.ContainsRune(name, '=') {
				summary.ignoredSettings++
				continue
			}
			lines = append(lines, [2]string{textUtf8, "quicklink:" + name})
		}
		if len(lines) > 0 {
			if patch.hotkeyLines != nil {
				*patch.hotkeyLines = append(*patch.hotkeyLines, lines...)
			} else {
				l := lines
				patch.hotkeyLines = &l
			}
		}
	}
}

func sortedStringKeys(m map[string]string) []string {
	keys := make([]string, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	return keys
}

func bkParseCustomCommands(bundle bkBundle, patch *bkPatch, summary *bkImportSummary) {
	file, ok := bundle["custom-commands.json"]
	if !ok {
		return
	}
	json, ok := bkParseJSON([]byte(file.data))
	if !ok || json.kind != bkJSONObject {
		return
	}
	idToName := map[string]string{}
	if list := json.get("customCommands"); list != nil && list.kind == bkJSONArray {
		var entries []bkCommand
		for i := range list.arr {
			item := &list.arr[i]
			if item.kind != bkJSONObject {
				continue
			}
			name, okN := bkJSONWide(item, "name")
			command, okC := bkJSONWide(item, "command")
			if !okN || !okC {
				continue
			}
			n := strings.Trim(name, " \t\r\n")
			cmd := strings.Trim(command, " \t\r\n")
			if n == "" || cmd == "" {
				continue
			}
			if bkHasNewline(n) || bkHasNewline(cmd) || strings.ContainsRune(n, '=') {
				summary.ignoredCommands++
				continue
			}
			duplicate := false
			for _, e := range entries {
				if strings.EqualFold(e.name, n) {
					duplicate = true
				}
			}
			if duplicate {
				continue
			}
			idStr := ""
			if id, ok := bkJSONWide(item, "id"); ok && id != "" {
				idStr = id
			} else {
				idStr = bkUUIDFor("command:", n)
			}
			idToName[idStr] = n
			showsOutput, _ := bkJSONGetBool(item, "showsOutput")
			line := cmd
			if showsOutput {
				line = "!" + cmd
			}
			if args := item.get("arguments"); args != nil && args.kind == bkJSONArray && len(args.arr) > 0 {
				summary.ignoredCommands++
			}
			rc, _ := bkJSONGetBool(item, "requiresConfirmation")
			sc, _ := bkJSONGetBool(item, "showsConfirmation")
			le, _ := bkJSONGetBool(item, "loadsShellEnvironment")
			if rc || sc || le {
				summary.ignoredCommands++
			}
			if wd := item.get("workingDirectory"); wd != nil && wd.kind == bkJSONString {
				summary.ignoredCommands++
			}
			entries = append(entries, bkCommand{name: n, line: line, id: bkCommandID(n)})
		}
		patch.commands = &entries
	}
	if hotkeys := json.get("hotkeys"); hotkeys != nil {
		res := bkParseHotkeyMaps(hotkeys, 2, summary)
		var lines [][2]string
		for _, id := range sortedStringKeys(res.commandKeys) {
			textUtf8 := res.commandKeys[id]
			name, ok := idToName[id]
			if !ok {
				summary.ignoredHotkeys++
				continue
			}
			lines = append(lines, [2]string{textUtf8, "command:" + name})
		}
		if len(lines) > 0 {
			if patch.hotkeyLines != nil {
				*patch.hotkeyLines = append(*patch.hotkeyLines, lines...)
			} else {
				l := lines
				patch.hotkeyLines = &l
			}
		}
	}
}

func bkParseWindowManagement(bundle bkBundle, summary *bkImportSummary) {
	file, ok := bundle["window-management.json"]
	if !ok {
		return
	}
	json, ok := bkParseJSON([]byte(file.data))
	if !ok || json.kind != bkJSONObject {
		return
	}
	for _, key := range []string{"windowLayouts", "windowRooms", "customWindowSizes"} {
		if list := json.get(key); list != nil && list.kind == bkJSONArray {
			summary.ignoredWindowItems += len(list.arr)
		}
	}
	if hotkeys := json.get("hotkeys"); hotkeys != nil {
		_ = bkParseHotkeyMaps(hotkeys, 3, summary)
	}
}

func bkParseClipboard(bundle bkBundle, patch *bkPatch, summary *bkImportSummary) {
	file, ok := bundle["clipboard/items.jsonl"]
	if !ok {
		return
	}
	at := 0
	for at < len(file.data) {
		end := strings.IndexByte(file.data[at:], '\n')
		var line string
		if end < 0 {
			line = file.data[at:]
			at = len(file.data)
		} else {
			line = file.data[at : at+end]
			at = at + end + 1
		}
		if line == "" {
			continue
		}
		json, ok := bkParseJSON([]byte(line))
		if !ok || json.kind != bkJSONObject {
			summary.skippedClips++
			continue
		}
		kind, ok := bkJSONWide(&json, "kind")
		if !ok {
			summary.skippedClips++
			continue
		}
		copiedAt := 0.0
		if created, ok := bkJSONWide(&json, "createdAt"); ok {
			if t, ok := bkParseIsoTime(created); ok {
				copiedAt = t
			}
		}
		pinnedAt := 0.0
		if pinned, ok := bkJSONWide(&json, "pinnedAt"); ok {
			if t, ok := bkParseIsoTime(pinned); ok {
				pinnedAt = t
			}
		}
		var imp bkClipImport
		valid := false
		switch kind {
		case "text":
			if text, ok := bkJSONWide(&json, "text"); ok && text != "" {
				imp.entry.kind = bkClipText
				imp.entry.text = text
				imp.entry.copiedAt = copiedAt
				imp.entry.pinnedAt = pinnedAt
				valid = true
			}
		case "image":
			imageName, ok := bkJSONWide(&json, "imageName")
			if !ok {
				continue
			}
			if !bkSafeFileName(imageName) {
				continue
			}
			img, ok := bundle["clipboard/images/"+imageName]
			if !ok {
				summary.missingImages++
				continue
			}
			data := []byte(img.data)
			if len(data) == 0 || len(data) > bkClipMaxImageBytes {
				continue
			}
			w, h, ok := bkPNGSize(data)
			if !ok {
				continue
			}
			hash := bkHashBytes(data)
			if hash == "" {
				continue
			}
			imp.entry.kind = bkClipImage
			imp.entry.hash = hash
			imp.entry.width = w
			imp.entry.height = h
			imp.entry.bytes = uint32(len(data))
			imp.entry.copiedAt = copiedAt
			imp.entry.pinnedAt = pinnedAt
			imp.png = data
			valid = true
		case "file":
			if text, ok := bkJSONWide(&json, "text"); ok && text != "" {
				imp.entry.kind = bkClipFiles
				imp.entry.paths = append(imp.entry.paths, text)
				imp.entry.copiedAt = copiedAt
				imp.entry.pinnedAt = pinnedAt
				valid = true
			}
		}
		if !valid {
			summary.skippedClips++
			continue
		}
		patch.clips = append(patch.clips, imp)
	}
}

func bkParseSnippets(bundle bkBundle, patch *bkPatch, summary *bkImportSummary) {
	keys := make([]string, 0, len(bundle))
	for k := range bundle {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	for _, path := range keys {
		if !strings.HasPrefix(path, "snippets/") {
			continue
		}
		name := path[len("snippets/"):]
		if strings.ContainsRune(name, '/') || !bkSafeFileName(name) || len(name) < 3 ||
			!strings.EqualFold(name[len(name)-3:], ".md") {
			continue
		}
		parsed, ok := bkParseSnippetMarkdown(bundle[path].data, name)
		if !ok {
			summary.ignoredSnippets++
			continue
		}
		if !parsed.enabled || parsed.showsConfirmation || parsed.pinned {
			summary.ignoredSnippets++
		}
		if bkHasNewline(parsed.snippet.name) || strings.ContainsAny(parsed.snippet.name, "[]") ||
			bkHasNewline(parsed.snippet.keyword) {
			summary.ignoredSnippets++
			continue
		}
		patch.snippets = append(patch.snippets, parsed.snippet)
	}
}

func bkParseNotes(bundle bkBundle, patch *bkPatch, summary *bkImportSummary) {
	keys := make([]string, 0, len(bundle))
	for k := range bundle {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	for _, path := range keys {
		if !strings.HasPrefix(path, "notes/") {
			continue
		}
		name := path[len("notes/"):]
		if strings.ContainsRune(name, '/') || !bkSafeFileName(name) || len(name) < 3 ||
			!strings.EqualFold(name[len(name)-3:], ".md") {
			continue
		}
		f := bundle[path]
		if !bkSafeWindowsFileName(name) {
			summary.ignoredNotes++
			continue
		}
		patch.notes = append(patch.notes, bkNoteFile{name: name, data: f.data, mtime: f.mtime})
	}
}

func bkParseLearning(bundle bkBundle, patch *bkPatch, summary *bkImportSummary) {
	if file, ok := bundle["learning/ranking.json"]; ok {
		if json, ok := bkParseJSON([]byte(file.data)); ok && json.kind == bkJSONObject {
			table := map[string]bkRankVisit{}
			for _, key := range bkSortedKeys(json.obj) {
				value := json.obj[key]
				if value.kind != bkJSONObject {
					continue
				}
				anchorS, okA := bkJSONWide(&value, "anchor")
				openedS, okO := bkJSONWide(&value, "openedAt")
				if !okA || !okO {
					continue
				}
				a, okA := bkParseIsoTime(anchorS)
				o, okO := bkParseIsoTime(openedS)
				if !okA || !okO {
					continue
				}
				v := bkRankVisit{anchor: a, openedAt: o}
				if terms := value.get("searchTerms"); terms != nil && terms.kind == bkJSONArray {
					for _, term := range terms.arr {
						if term.kind == bkJSONString {
							v.terms = append(v.terms, term.str)
						}
					}
				}
				table[key] = v
			}
			patch.ranking = &table
			patch.hasRanking = true
		}
	}
	for _, part := range []string{"learning/emoji.json", "learning/calculator.json"} {
		if file, ok := bundle[part]; ok {
			if json, ok := bkParseJSON([]byte(file.data)); ok && json.kind == bkJSONArray {
				summary.ignoredLearning += len(json.arr)
			}
		}
	}
}

func bkParseBundle(bundle bkBundle, patch *bkPatch, summary *bkImportSummary, errText *string) bool {
	var manifest bkManifest
	if !bkReadManifest(bundle, &manifest, errText) {
		return false
	}
	*patch = bkPatch{}
	*summary = bkImportSummary{}
	if manifest.has("configuration") {
		bkParseConfiguration(bundle, patch, summary)
	}
	if manifest.has("quicklinks") {
		bkParseQuicklinks(bundle, patch, summary)
	}
	if manifest.has("customCommands") {
		bkParseCustomCommands(bundle, patch, summary)
	}
	if manifest.has("windowManagement") {
		bkParseWindowManagement(bundle, summary)
	}
	if manifest.has("clipboard") {
		bkParseClipboard(bundle, patch, summary)
	}
	if manifest.has("snippets") {
		bkParseSnippets(bundle, patch, summary)
	}
	if manifest.has("notes") {
		bkParseNotes(bundle, patch, summary)
	}
	if manifest.has("learning") {
		bkParseLearning(bundle, patch, summary)
	}
	return true
}

// ---- Applying a patch to a model ----

func bkClipDuplicate(history *bkClipHistory, incoming *bkClipEntry) bool {
	if incoming.kind == bkClipText {
		return history.findText(incoming.text) >= 0
	}
	for i := range history.entries {
		e := &history.entries[i]
		if e.kind != incoming.kind {
			continue
		}
		if incoming.kind == bkClipImage && e.hash == incoming.hash {
			return true
		}
		if incoming.kind == bkClipFiles && bkSamePaths(e.paths, incoming.paths) {
			return true
		}
	}
	return false
}

func bkUniqueNoteName(model *bkModel, wanted string) string {
	exists := func(n string) bool {
		for _, note := range model.notes {
			if strings.EqualFold(note.name, n) {
				return true
			}
		}
		return false
	}
	if !exists(wanted) {
		return wanted
	}
	stem := wanted[:len(wanted)-3]
	ext := wanted[len(wanted)-3:]
	for n := 2; ; n++ {
		candidate := fmt.Sprintf("%s %d%s", stem, n, ext)
		if bkSafeWindowsFileName(candidate) && !exists(candidate) {
			return candidate
		}
	}
}

func bkApplyPatch(model *bkModel, patch *bkPatch, summary *bkImportSummary, now float64) {
	_ = now
	if patch.clipboardHistory != nil {
		model.clipboardHistory = *patch.clipboardHistory
		summary.settingsFields++
	}
	if patch.hotkey != nil {
		model.hotkey = *patch.hotkey
		summary.hotkeys++
	}
	if patch.clipboardHotkey != nil {
		model.clipboardHotkey = *patch.clipboardHotkey
		summary.hotkeys++
	}
	if patch.aliases != nil {
		model.aliases = append([]bkAlias(nil), (*patch.aliases)...)
		summary.aliases = len(*patch.aliases)
	}
	if patch.favorites != nil {
		model.favorites = append([]string(nil), (*patch.favorites)...)
		summary.favorites = len(*patch.favorites)
	}
	if patch.quicklinks != nil {
		model.quicklinks = nil
		for _, q := range *patch.quicklinks {
			model.quicklinks = append(model.quicklinks, q)
		}
		summary.quicklinks = len(model.quicklinks)
	}
	if patch.commands != nil {
		model.commands = append([]bkCommand(nil), (*patch.commands)...)
		summary.customCommands = len(model.commands)
	}
	if patch.hotkeyLines != nil {
		for _, line := range *patch.hotkeyLines {
			kept := model.hotkeys[:0]
			for _, existing := range model.hotkeys {
				if strings.EqualFold(existing[1], line[1]) {
					continue
				}
				kept = append(kept, existing)
			}
			model.hotkeys = append(kept, line)
			summary.hotkeys++
		}
	}
	for _, snippet := range patch.snippets {
		exists := false
		for _, existing := range model.snippets {
			if existing.name == snippet.name && existing.text == snippet.text {
				exists = true
				break
			}
		}
		if exists {
			continue
		}
		model.snippets = append(model.snippets, snippet)
		summary.snippets++
	}
	for i := range patch.clips {
		incoming := &patch.clips[i]
		if incoming.entry.kind == bkClipImage {
			if len(incoming.png) > 0 {
				if model.images == nil {
					model.images = map[string][]byte{}
				}
				model.images[incoming.entry.hash] = append([]byte(nil), incoming.png...)
			}
			if incoming.entry.hash == "" {
				summary.skippedClips++
				continue
			}
		}
		if bkClipDuplicate(&model.clips, &incoming.entry) {
			continue
		}
		model.clips.entries = append([]bkClipEntry{incoming.entry}, model.clips.entries...)
		summary.clipboard++
	}
	if len(patch.clips) > 0 {
		model.clips.trim()
	}
	for _, note := range patch.notes {
		if !bkSafeWindowsFileName(note.name) {
			summary.ignoredNotes++
			continue
		}
		added := note
		added.name = bkUniqueNoteName(model, added.name)
		model.notes = append(model.notes, added)
		summary.notes++
	}
	if patch.ranking != nil {
		model.ranking = map[string]bkRankVisit{}
		for k, v := range *patch.ranking {
			model.ranking[k] = v
		}
		summary.learning = len(*patch.ranking)
	}
}

func bkSafeFileName(name string) bool {
	return name != "" && name != "." && name != ".." && !strings.ContainsAny(name, "/\\:\x00")
}

func bkSafeWindowsFileName(name string) bool {
	if name == "" || name == "." || name == ".." || len(name) > 200 {
		return false
	}
	if name[len(name)-1] == ' ' || name[len(name)-1] == '.' {
		return false
	}
	for _, c := range name {
		if c < 32 || strings.ContainsRune("<>:\"/\\|?*", c) {
			return false
		}
	}
	stem := name
	if dot := strings.IndexByte(stem, '.'); dot >= 0 {
		stem = stem[:dot]
	}
	stem = strings.ToUpper(stem)
	reserved := []string{"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
		"LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"}
	for _, r := range reserved {
		if stem == r {
			return false
		}
	}
	return true
}

func bkApplySettingsIniText(existing string, patch *bkPatch) string {
	lines := bkSplitIniLines(existing)
	if patch.clipboardHistory != nil {
		if *patch.clipboardHistory {
			bkIniSetGeneralKey(&lines, "clipboardHistory", "on")
		} else {
			bkIniSetGeneralKey(&lines, "clipboardHistory", "off")
		}
	}
	if patch.hotkey != nil {
		bkIniSetGeneralKey(&lines, "hotkey", *patch.hotkey)
	}
	if patch.clipboardHotkey != nil {
		bkIniSetGeneralKey(&lines, "clipboardHotkey", *patch.clipboardHotkey)
	}
	if patch.aliases != nil {
		var e [][2]string
		for _, a := range *patch.aliases {
			e = append(e, [2]string{a.name, a.target})
		}
		bkIniReplaceSection(&lines, "Aliases", e, false)
	}
	if patch.favorites != nil {
		var e [][2]string
		for i, fav := range *patch.favorites {
			e = append(e, [2]string{fmt.Sprintf("%d", i+1), fav})
		}
		bkIniReplaceSection(&lines, "Favorites", e, false)
	}
	if patch.quicklinks != nil {
		var e [][2]string
		for _, q := range *patch.quicklinks {
			e = append(e, [2]string{q[0], q[1]})
		}
		bkIniReplaceSection(&lines, "Quicklinks", e, false)
	}
	if patch.commands != nil {
		var e [][2]string
		for _, c := range *patch.commands {
			e = append(e, [2]string{c.name, c.line})
		}
		bkIniReplaceSection(&lines, "Commands", e, false)
	}
	if patch.hotkeyLines != nil {
		var e [][2]string
		for _, h := range *patch.hotkeyLines {
			e = append(e, [2]string{h[0], h[1]})
		}
		bkIniReplaceSection(&lines, "Hotkeys", e, true)
	}
	return bkJoinIniLines(lines)
}

func bkPatchHasSettings(patch *bkPatch) bool {
	return patch.hotkey != nil || patch.clipboardHotkey != nil || patch.clipboardHistory != nil || patch.aliases != nil ||
		patch.favorites != nil || patch.quicklinks != nil || patch.commands != nil || patch.hotkeyLines != nil
}

// ---- Disk gather/export/restore ----

func bkGatherFromDisk(dataDir string, now float64, includeImages bool, model *bkModel, errText *string) bool {
	*model = bkModel{clipboardHistory: true}
	settingsPath := filepath.Join(dataDir, "settings.ini")
	snippetsPath := filepath.Join(dataDir, "snippets.ini")
	rankingPath := filepath.Join(dataDir, "launcher-ranking.tsv")
	clipsPath := filepath.Join(dataDir, "clipboard.bin")
	clipsDir := filepath.Join(dataDir, "clips")
	notesDir := filepath.Join(dataDir, "notes")
	settingsText := ""
	if bkFileExists(settingsPath) {
		bytes, ok := bkReadFile(settingsPath, 16<<20)
		if !ok {
			*errText = "Couldn't read settings.ini."
			return false
		}
		settingsText = bkDecodeText(bytes)
	}
	model.hotkey = bkIniValue(settingsText, "General", "hotkey")
	model.clipboardHotkey = bkIniValue(settingsText, "General", "clipboardHotkey")
	history := bkIniValue(settingsText, "General", "clipboardHistory")
	model.clipboardHistory = !strings.EqualFold(history, "off")
	model.hotkeys = append(model.hotkeys, bkIniEntries(settingsText, "Hotkeys")...)
	aliasEntries := bkIniEntries(settingsText, "Aliases")
	model.aliases = bkParseAliases(bkIniEntriesText(aliasEntries))
	model.favorites = bkParseFavorites(bkIniEntriesText(bkIniEntries(settingsText, "Favorites")))
	model.quicklinks = bkParsePairs(bkIniEntriesText(bkIniEntries(settingsText, "Quicklinks")))
	model.commands = bkParseCommandsSection(bkIniEntriesText(bkIniEntries(settingsText, "Commands")))
	if bkFileExists(snippetsPath) {
		model.snippets = bkSnippetLoad(snippetsPath)
	}
	if bkFileExists(rankingPath) {
		model.ranking = bkRankingLoad(rankingPath, now)
	}
	if bkFileExists(clipsPath) {
		model.clips = *bkClipLoad(clipsPath, clipsDir)
		if includeImages {
			for i := range model.clips.entries {
				e := &model.clips.entries[i]
				if e.kind != bkClipImage {
					continue
				}
				if png, ok := bkClipReadImage(clipsDir, e.hash); ok {
					if model.images == nil {
						model.images = map[string][]byte{}
					}
					model.images[e.hash] = png
				}
			}
		}
	}
	if info, err := os.Stat(notesDir); err == nil && info.IsDir() {
		for _, rawName := range bkListDirectoryFiles(notesDir, "*.md") {
			if len(rawName) < 3 || !strings.EqualFold(rawName[len(rawName)-3:], ".md") {
				continue
			}
			if !bkSafeWindowsFileName(rawName) {
				continue
			}
			full := filepath.Join(notesDir, rawName)
			bytes, ok := bkReadFile(full, 32<<20)
			if !ok {
				continue
			}
			mtime := bkFileMtimeSeconds(full)
			model.notes = append(model.notes, bkNoteFile{name: rawName, data: string(bytes), mtime: mtime})
		}
	}
	return true
}

func bkParsePairs(text string) [][2]string {
	var entries [][2]string
	start := 0
	for start <= len(text) {
		end := start
		for end < len(text) && text[end] != 0 && text[end] != '\n' {
			end++
		}
		line := strings.Trim(text[start:end], " \t\r\n")
		start = end + 1
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := strings.Trim(line[:eq], " \t\r\n")
		value := strings.Trim(line[eq+1:], " \t\r\n")
		if key != "" && value != "" {
			entries = append(entries, [2]string{key, value})
		}
	}
	return entries
}

func bkParseAliases(text string) []bkAlias {
	pairs := bkParsePairs(text)
	out := make([]bkAlias, 0, len(pairs))
	for _, p := range pairs {
		out = append(out, bkAlias{p[0], p[1]})
	}
	return out
}

func bkParseFavorites(text string) []string {
	type numbered struct {
		n     int
		value string
	}
	var nums []numbered
	for _, p := range bkParsePairs(text) {
		key := p[0]
		if key == "" || len(key) > 9 {
			continue
		}
		allDigits := true
		for i := 0; i < len(key); i++ {
			if key[i] < '0' || key[i] > '9' {
				allDigits = false
				break
			}
		}
		if !allDigits {
			continue
		}
		n := bkAtoiStrict(key)
		if n > 0 {
			nums = append(nums, numbered{n, p[1]})
		}
	}
	sort.SliceStable(nums, func(i, j int) bool { return nums[i].n < nums[j].n })
	out := make([]string, 0, len(nums))
	for _, e := range nums {
		out = append(out, e.value)
	}
	return out
}

func bkExportToFile(dataDir, outPath string, now float64, summary *bkExportSummary, errText *string) bool {
	var model bkModel
	if !bkGatherFromDisk(dataDir, now, true, &model, errText) {
		return false
	}
	bundle := bkBundle{}
	if !bkBuildBundle(&model, bkVersion, now, bundle, summary) {
		*errText = "Couldn't build the backup."
		return false
	}
	var bytes []byte
	if ok, _ := bkPackArchive(bundle, &bytes); !ok {
		*errText = "Couldn't write the backup file."
		return false
	}
	if !bkWriteBytesAtomic(outPath, bytes) {
		*errText = "Couldn't write the backup file."
		return false
	}
	return true
}

func bkPrepareRestoreFile(path string, out *bkPreparedRestore, errText *string) bool {
	*out = bkPreparedRestore{bundle: bkBundle{}}
	bytes, ok := bkReadFile(path, 2<<30)
	if !ok {
		*errText = "Couldn't read the backup file."
		return false
	}
	var err string
	if ok, msg := bkUnpackArchive(bytes, out.bundle); !ok {
		*errText = msg
		return false
	}
	if !bkReadManifest(out.bundle, &out.manifest, &err) {
		*errText = err
		return false
	}
	if !bkParseBundle(out.bundle, &out.patch, &out.summary, &err) {
		*errText = err
		return false
	}
	return true
}

func bkCopyCurrentFiles(dataDir string, backupDir *string, errText *string) bool {
	root := filepath.Join(dataDir, "backups")
	if !bkEnsureDir(root) {
		*errText = "Couldn't create the backups folder."
		return false
	}
	ts := time.Now().Format("20060102-150405")
	dir := filepath.Join(root, ts)
	for n := 2; ; n++ {
		if _, err := os.Stat(dir); err != nil {
			break
		}
		dir = filepath.Join(root, fmt.Sprintf("%s-%d", ts, n))
	}
	if err := os.Mkdir(dir, 0o755); err != nil {
		*errText = "Couldn't create the backup folder."
		return false
	}
	*backupDir = dir
	for _, name := range []string{"settings.ini", "snippets.ini", "launcher-ranking.tsv", "clipboard.bin"} {
		if !bkCopyFileIfExists(filepath.Join(dataDir, name), filepath.Join(dir, name)) {
			*errText = "Couldn't copy current files into the backup folder."
			return false
		}
	}
	for _, sub := range []struct{ name, pattern string }{{"clips", "*"}, {"notes", "*.md"}} {
		srcDir := filepath.Join(dataDir, sub.name)
		if info, err := os.Stat(srcDir); err != nil || !info.IsDir() {
			continue
		}
		names := bkListDirectoryFiles(srcDir, sub.pattern)
		if len(names) == 0 {
			continue
		}
		dstDir := filepath.Join(dir, sub.name)
		if err := os.Mkdir(dstDir, 0o755); err != nil {
			*errText = "Couldn't copy current files into the backup folder."
			return false
		}
		for _, name := range names {
			if !bkCopyFileIfExists(filepath.Join(srcDir, name), filepath.Join(dstDir, name)) {
				*errText = "Couldn't copy current files into the backup folder."
				return false
			}
		}
	}
	return true
}

func bkApplyRestoreDisk(dataDir string, prepared *bkPreparedRestore, summary *bkImportSummary, now float64, backupDir *string, errText *string) bool {
	if !bkCopyCurrentFiles(dataDir, backupDir, errText) {
		return false
	}
	var current bkModel
	if !bkGatherFromDisk(dataDir, now, false, &current, errText) {
		return false
	}
	settingsPath := filepath.Join(dataDir, "settings.ini")
	snippetsPath := filepath.Join(dataDir, "snippets.ini")
	rankingPath := filepath.Join(dataDir, "launcher-ranking.tsv")
	clipsPath := filepath.Join(dataDir, "clipboard.bin")
	clipsDir := filepath.Join(dataDir, "clips")
	notesDir := filepath.Join(dataDir, "notes")
	originalSettings := ""
	if bytes, ok := bkReadFile(settingsPath, 16<<20); ok {
		originalSettings = bkDecodeText(bytes)
	}
	originalSnippets := ""
	if bytes, ok := bkReadFile(snippetsPath, 4<<20); ok {
		originalSnippets = bkDecodeText(bytes)
	}
	originalSnippetsCount := len(current.snippets)
	originalNotesCount := len(current.notes)

	*summary = prepared.summary
	bkApplyPatch(&current, &prepared.patch, summary, now)

	if len(prepared.patch.clips) > 0 {
		_ = bkEnsureDir(clipsDir)
		current.clips.dir = clipsDir
		for _, imp := range prepared.patch.clips {
			if imp.entry.kind == bkClipImage && len(imp.png) > 0 {
				if !bkClipWriteImage(clipsDir, imp.entry.hash, imp.png) {
					*errText = "Couldn't write the restored clipboard images."
					return false
				}
			}
		}
		for i := range current.clips.entries {
			e := &current.clips.entries[i]
			if e.kind == bkClipText && !current.clips.externalizeText(e) {
				*errText = "Couldn't write the restored clipboard history."
				return false
			}
		}
		if !bkClipSave(&current.clips, clipsPath) {
			*errText = "Couldn't save the restored clipboard history."
			return false
		}
	}
	if prepared.patch.ranking != nil {
		if !bkRankingSave(current.ranking, rankingPath) {
			*errText = "Couldn't save the restored launcher ranking."
			return false
		}
	}
	if bkPatchHasSettings(&prepared.patch) {
		updated := bkApplySettingsIniText(originalSettings, &prepared.patch)
		if !bkWriteTextAtomic(settingsPath, updated, true) {
			*errText = "Couldn't write settings.ini."
			return false
		}
	}
	if summary.snippets > 0 {
		var appendText strings.Builder
		for i := originalSnippetsCount; i < len(current.snippets); i++ {
			s := current.snippets[i]
			if s.name != "" && !strings.ContainsAny(s.name, "\n\r[]") {
				appendText.WriteString("[" + s.name + "]\r\n")
				if s.keyword != "" {
					appendText.WriteString("keyword=" + s.keyword + "\r\n")
				}
				appendText.WriteString("---\r\n" + s.text + "\r\n===\r\n")
			}
		}
		if originalSnippets != "" && originalSnippets[len(originalSnippets)-1] != '\n' && originalSnippets[len(originalSnippets)-1] != '\r' {
			originalSnippets += "\r\n"
		}
		if !bkWriteTextAtomic(snippetsPath, originalSnippets+appendText.String(), false) {
			*errText = "Couldn't write snippets.ini."
			return false
		}
	}
	if summary.notes > 0 {
		_ = bkEnsureDir(notesDir)
		for i := originalNotesCount; i < len(current.notes); i++ {
			note := current.notes[i]
			if !bkSafeWindowsFileName(note.name) {
				continue
			}
			path := filepath.Join(notesDir, note.name)
			if !bkWriteBytesAtomic(path, []byte(note.data)) {
				*errText = "Couldn't write notes."
				return false
			}
			bkSetFileMtime(path, note.mtime)
		}
	}
	return true
}

func bkHasSettingsText() string { return "" }

// ---- Human-readable summaries ----

func bkExportSummaryText(s *bkExportSummary) string {
	var b strings.Builder
	b.WriteString("Saved a NanoCast backup (format 2).\n\n")
	b.WriteString("Settings & Shortcuts\n")
	fmt.Fprintf(&b, "Clipboard History: %d clips\n", s.manifest.count("clipboard"))
	fmt.Fprintf(&b, "Snippets: %d\n", s.manifest.count("snippets"))
	fmt.Fprintf(&b, "Notes: %d\n", s.manifest.count("notes"))
	fmt.Fprintf(&b, "Quicklinks: %d\n", s.manifest.count("quicklinks"))
	fmt.Fprintf(&b, "Custom Commands: %d\n", s.manifest.count("customCommands"))
	b.WriteString("Window Management: empty (Windows has no layouts or rooms)\n")
	fmt.Fprintf(&b, "Launcher Learning: %d records\n", s.manifest.count("learning"))
	if s.missingImages > 0 {
		fmt.Fprintf(&b, "\n%d clipboard images were unavailable and skipped.", s.missingImages)
	}
	if s.missingTexts > 0 {
		fmt.Fprintf(&b, "\n%d clipboard text clips were unavailable and skipped.", s.missingTexts)
	}
	if s.skippedHotkeys > 0 {
		fmt.Fprintf(&b, "\n%d shortcuts couldn't be converted and were skipped.", s.skippedHotkeys)
	}
	return b.String()
}

func bkRestoreSummaryText(s *bkImportSummary) string {
	var lines []string
	addLine := func(line string) { lines = append(lines, line) }
	if s.settingsFields > 0 {
		addLine(fmt.Sprintf("Applied %d settings.", s.settingsFields))
	}
	if s.hotkeys > 0 {
		addLine(fmt.Sprintf("Applied %d shortcuts.", s.hotkeys))
	}
	if s.favorites > 0 {
		addLine(fmt.Sprintf("Applied %d favorites.", s.favorites))
	}
	if s.aliases > 0 {
		addLine(fmt.Sprintf("Applied %d aliases.", s.aliases))
	}
	if s.quicklinks > 0 {
		addLine(fmt.Sprintf("Applied %d quicklinks.", s.quicklinks))
	}
	if s.customCommands > 0 {
		addLine(fmt.Sprintf("Applied %d custom commands.", s.customCommands))
	}
	if s.clipboard > 0 {
		addLine(fmt.Sprintf("Imported %d clipboard clips.", s.clipboard))
	}
	if s.snippets > 0 {
		addLine(fmt.Sprintf("Imported %d snippets.", s.snippets))
	}
	if s.notes > 0 {
		addLine(fmt.Sprintf("Imported %d notes.", s.notes))
	}
	if s.learning > 0 {
		addLine(fmt.Sprintf("Replaced launcher learning with %d records.", s.learning))
	}
	ignoredTotal := s.ignoredSettings + s.ignoredHotkeys + s.ignoredCommands + s.ignoredSnippets +
		s.ignoredNotes + s.ignoredWindowItems + s.ignoredLearning
	if ignoredTotal > 0 {
		line := "Skipped items Windows doesn't support:"
		if s.ignoredSettings > 0 {
			line += fmt.Sprintf(" %d settings/items,", s.ignoredSettings)
		}
		if s.ignoredHotkeys > 0 {
			line += fmt.Sprintf(" %d shortcuts,", s.ignoredHotkeys)
		}
		if s.ignoredCommands > 0 {
			line += fmt.Sprintf(" %d custom-command options,", s.ignoredCommands)
		}
		if s.ignoredSnippets > 0 {
			line += fmt.Sprintf(" %d snippet options,", s.ignoredSnippets)
		}
		if s.ignoredNotes > 0 {
			line += fmt.Sprintf(" %d notes,", s.ignoredNotes)
		}
		if s.ignoredWindowItems > 0 {
			line += fmt.Sprintf(" %d window layouts/rooms/sizes,", s.ignoredWindowItems)
		}
		if s.ignoredLearning > 0 {
			line += fmt.Sprintf(" %d emoji/calculator learning records,", s.ignoredLearning)
		}
		if strings.HasSuffix(line, ",") {
			line = line[:len(line)-1]
		}
		line += "."
		addLine(line)
	}
	if s.duplicateHotkeys > 0 {
		addLine(fmt.Sprintf("Skipped %d duplicate shortcuts.", s.duplicateHotkeys))
	}
	if s.missingImages > 0 {
		addLine(fmt.Sprintf("%d clipboard images were missing from the backup.", s.missingImages))
	}
	if s.skippedClips > 0 {
		addLine(fmt.Sprintf("Skipped %d unreadable or missing clips.", s.skippedClips))
	}
	if len(lines) == 0 {
		return "Nothing to import from this file."
	}
	return strings.Join(lines, "\n")
}
