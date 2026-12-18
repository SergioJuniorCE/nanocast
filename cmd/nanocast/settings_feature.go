// Launcher glue for the settings core: reload notifications, launcher and
// per-command hotkey registration, aliases in search and favorites first on an
// empty query. Kept out of main.go/features.go; the only main.go changes are
// small calls into this file.
package main

import (
	"log"
	"path/filepath"
	"strings"

	"github.com/egoist/mygo"
)

type launcherSettings struct {
	aliases   []userAlias
	favorites []string

	aliasVersion       int
	builtAliasVersion  int
	aliasApps          []mygo.InstalledApp
	aliasMap           map[string]SearchText
	hotkeysActive      bool
	registeredLauncher string // accelerator registered with mygo.GlobalShortcut
	launcherIsWinTap   bool
	registeredBindings []string
	registerHotkey     func(acc string, fn func()) error
	unregisterHotkey   func(acc string)
	startWinTap        func(fn func()) error
	stopWinTap         func()

	uninstallKey   hotkey
	uninstallKeyOn bool

	hotkeyNotice string
}

func init() {
	registerFeature(feature{name: "settings", start: startSettingsFeature})
}

// initSettings is called while newLauncherWith builds the launcher, before
// commands are built, so features can read settings during construction.
func (l *launcher) initSettings(configDir string) {
	// Decide first run before configureSettings writes the template, which
	// would make every profile look existing; the pending marker carries it.
	if onboardingNeeded(filepath.Join(configDir, "settings.ini"), configDir) {
		onboardingBegin(configDir)
	}
	configureSettings(configDir)
	l.settings = &launcherSettings{
		registerHotkey:   mygo.GlobalShortcut.Register,
		unregisterHotkey: mygo.GlobalShortcut.Unregister,
		startWinTap:      startWinTapHook,
		stopWinTap:       stopWinTapHook,
	}
	settingsUIHotkeyFreeHook = l.hotkeyFree
	settingsUISettingsChangedHook = func() { l.applyReloadedSettings() }
	l.applySettings()
}

func startSettingsFeature(l *launcher) {
	st := l.settings
	if st == nil {
		return
	}
	st.hotkeysActive = true
	l.registerBindings()
	onSettingsReload(func() { l.scheduleSettingsReload() })
}

// applySettings reloads aliases and favorites from the cached settings text.
func (l *launcher) applySettings() {
	st := l.settings
	if st == nil {
		return
	}
	text := settingsSnapshot()
	st.aliases = parseAliases(strings.Join(iniSectionLines(text, "Aliases"), "\n"))
	st.favorites = parseFavorites(strings.Join(iniSectionLines(text, "Favorites"), "\n"))
	st.aliasVersion++
	st.aliasMap = nil
	st.aliasApps = nil
	l.applyUninstallKey()
	l.reloadUserLists() // home screen favorites and row keycaps
	// [Appearance] blur follows C++ applyBackdrop's settingEnabled: on unless
	// 0/off/false/no; absent/blank stays on. (main's --glass flag can force it.)
	l.useGlass = blurSettingEnabled()
}

// blurSettingEnabled reads [Appearance] blur with C++ currency::settingEnabled
// semantics: true unless the value is 0, off, false or no.
func blurSettingEnabled() bool {
	value := ""
	if found, ok := lookupSetting(settingsSnapshot(), "Appearance", "blur"); ok {
		value = found
	}
	return currencySettingEnabled(value)
}

// applyUninstallKey reads [General] uninstallKey: Delete when the line is
// missing, off when empty, parsed like hotkey::parse otherwise.
func (l *launcher) applyUninstallKey() {
	st := l.settings
	if st == nil {
		return
	}
	text := trimIni(settingString("General", "uninstallKey", "Delete"))
	st.uninstallKeyOn = false
	st.uninstallKey = hotkey{}
	if text == "" {
		return
	}
	key, ok := parseHotkey(text)
	if !ok {
		log.Printf("uninstallKey=%s is not a key, so it is off.", text)
		return
	}
	st.uninstallKey = key
	st.uninstallKeyOn = true
}

// applyReloadedSettings reapplies everything after settings.ini changed:
// aliases, favorites, the launcher hotkey and per-command bindings.
func (l *launcher) applyReloadedSettings() {
	st := l.settings
	if st == nil {
		return
	}
	l.applySettings()
	l.rebuildCommands()
	l.reloadFeatureSettings()
	if !st.hotkeysActive {
		return
	}
	l.unregisterBindings()
	l.unregisterLauncherHotkey()
	l.registerLauncherHotkey()
	l.registerBindings()
}

// reloadFeatureSettings applies settings-owned toggles that are not commands,
// matching the C++ applySettings(): clipboard watcher/hotkey, snippet keyword
// hooks and quick action cancellation.
func (l *launcher) reloadFeatureSettings() {
	if v, ok := clipStates.Load(l); ok {
		if c := v.(*clipFeature); c.started {
			c.applySettings(l)
		}
	}
	applySnippetKeywordSettings(l)
	applyQuickActionSettings(l)
	applyDictationSettings()
}

func (l *launcher) scheduleSettingsReload() {
	// A reload hook belongs to the profile configured when its feature
	// started; a launcher from an earlier profile in tests must not react to
	// the new profile's settings.
	if path := settingsFilePathSnapshot(); path != "" && path != filepath.Join(l.configDir, "settings.ini") {
		return
	}
	fn := func() { l.applyReloadedSettings() }
	if l.panel != nil {
		l.panel.Update(fn)
		return
	}
	mygo.RunOnMain(fn)
}

// reloadSettings rereads settings.ini and applies it at once, called by the
// tray menu, like C++ applySettings.
func (l *launcher) reloadSettings() {
	reloadSettingsFile()
	if l.settings == nil {
		return
	}
	if l.settings.hotkeysActive {
		l.applyReloadedSettings()
	} else {
		l.applySettings()
	}
}

func (l *launcher) openSettingsFile() {
	settingsMu.RLock()
	path := settingsFilePath
	settingsMu.RUnlock()
	if path == "" {
		return
	}
	if err := ensureSettingsTemplate(path); err != nil {
		log.Print(err)
		return
	}
	if err := mygo.Shell.OpenPath(path); err != nil {
		log.Print(err)
	}
}

func (l *launcher) updateTrayTooltip() {
	if l.tray == nil {
		return
	}
	tip := "NanoCast (no hotkey: click to open)"
	if l.shortcut != "" {
		tip = "NanoCast (" + l.shortcut + ")"
	}
	l.tray.SetToolTip(tip)
}

// registerLauncherHotkey registers [General] hotkey, falling back to the
// built-in shortcuts when it is unset or unavailable.
func (l *launcher) registerLauncherHotkey() {
	st := l.settings
	if st == nil {
		return
	}
	l.unregisterLauncherHotkey()
	saved := trimIni(settingString("General", "hotkey", ""))
	candidates := make([]string, 0, 1+len(shortcuts))
	if saved != "" {
		candidates = append(candidates, saved)
	}
	for _, s := range shortcuts {
		if s != saved {
			candidates = append(candidates, s)
		}
	}
	registered := false
	for _, text := range candidates {
		if winOnly(text) {
			trigger := func() {
				if l.panel != nil {
					l.panel.Update(l.toggle)
				} else {
					mygo.RunOnMain(l.toggle)
				}
			}
			if err := st.startWinTap(trigger); err != nil {
				if text == saved {
					log.Printf("hotkey %q: %v", text, err)
				}
				continue
			}
			st.launcherIsWinTap = true
			l.shortcut = text
			registered = true
			break
		}
		key, ok := parseHotkey(text)
		if !ok {
			if text == saved {
				log.Printf("hotkey %q: not a hotkey NanoCast can read", text)
			}
			continue
		}
		acc := formatHotkey(key.Mods, key.VK)
		if acc == "" {
			continue
		}
		if err := st.registerHotkey(acc, l.toggle); err != nil {
			if text == saved {
				log.Printf("shortcut %s: %v", text, err)
			}
			continue
		}
		st.registeredLauncher = acc
		l.shortcut = text
		registered = true
		break
	}
	if !registered {
		l.shortcut = ""
	}
	if l.shortcut == "" {
		st.hotkeyNotice = "Alt+Space and Ctrl+Alt+Space are taken by other apps. Pick another shortcut, or open NanoCast from the tray."
	} else if saved != "" && !strings.EqualFold(saved, l.shortcut) {
		st.hotkeyNotice = "\"" + saved + "\" isn't available, so NanoCast is using " + l.shortcut + " for now."
	} else if saved == "" && !strings.EqualFold(l.shortcut, "Alt+Space") {
		st.hotkeyNotice = "Alt+Space is taken, so NanoCast is using " + l.shortcut + "."
	} else {
		st.hotkeyNotice = ""
	}
	l.updateTrayTooltip()
}

// hotkeyFree mirrors C++ settingsHotkeyFree: a hotkey is free when it is the
// launcher's current hotkey or, while clipboard history is on, its clipboard
// hotkey, or when the system can register it.
func (l *launcher) hotkeyFree(text string) bool {
	if winOnly(text) {
		return true
	}
	key, ok := parseHotkey(text)
	if !ok {
		return false
	}
	if l.shortcut != "" {
		if cur, ok := parseHotkey(l.shortcut); ok && cur == key {
			return true
		}
	}
	if clipboardHistoryEnabled(l) {
		clip := strings.TrimSpace(settingString("General", "clipboardHotkey", ""))
		clip = strings.Trim(clip, "\"'")
		if cur, ok := parseHotkey(clip); ok && cur == key {
			return true
		}
	}
	st := l.settings
	if st == nil || st.registerHotkey == nil {
		return true
	}
	acc := formatHotkey(key.Mods, key.VK)
	if acc == "" {
		return false
	}
	if err := st.registerHotkey(acc, func() {}); err != nil {
		return false
	}
	st.unregisterHotkey(acc)
	return true
}

func (l *launcher) unregisterLauncherHotkey() {
	st := l.settings
	if st == nil {
		return
	}
	if st.launcherIsWinTap {
		st.stopWinTap()
		st.launcherIsWinTap = false
	}
	if st.registeredLauncher != "" {
		st.unregisterHotkey(st.registeredLauncher)
		st.registeredLauncher = ""
	}
}

func (l *launcher) bindingCommandIDs() []string {
	ids := make([]string, 0, len(l.commands)+8)
	for i := range l.commands {
		ids = append(ids, l.commands[i].id)
	}
	// C++ commandIds() also includes saved layouts and rooms by name/ID.
	for _, layout := range layLoad(filepath.Join(l.configDir, "layouts.ini")) {
		if layout.Name != "" {
			ids = append(ids, layID(layout.Name))
		}
	}
	for _, room := range roomLoadRooms(filepath.Join(l.configDir, "rooms.ini")) {
		if room.Name != "" {
			ids = append(ids, roomID(room.Name))
		}
	}
	return ids
}

func (l *launcher) registerBindings() {
	st := l.settings
	if st == nil || !st.hotkeysActive {
		return
	}
	l.unregisterBindings()
	parsed := parseBindingsSection(settingSectionText("Hotkeys"))
	for _, line := range parsed.Invalid {
		log.Printf("hotkeys: [Hotkeys] line %q is not one NanoCast can read", line)
	}
	apps := l.apps.Peek()
	ids := l.bindingCommandIDs()
	for _, b := range parsed.Bindings {
		acc := formatHotkey(b.Key.Mods, b.Key.VK)
		if acc == "" {
			log.Printf("hotkeys: %q is not one NanoCast can register", b.HotkeyText)
			continue
		}
		target := b.Target
		if err := st.registerHotkey(acc, func() { l.fireBindingTarget(target) }); err != nil {
			log.Printf("hotkeys: %s: %v", b.HotkeyText, err)
			continue
		}
		st.registeredBindings = append(st.registeredBindings, acc)
		if len(apps) > 0 && resolveBindingTarget(b.Target, apps, ids).Kind == bindingNone {
			log.Printf("hotkeys: %q is for %q, which matches no app or command", b.HotkeyText, b.Target)
		}
	}
}

func (l *launcher) unregisterBindings() {
	st := l.settings
	if st == nil {
		return
	}
	for _, acc := range st.registeredBindings {
		st.unregisterHotkey(acc)
	}
	st.registeredBindings = st.registeredBindings[:0]
}

// fireBindingTarget resolves a [Hotkeys] target at press time, since the app
// list may have refreshed since registration.
func (l *launcher) fireBindingTarget(target string) {
	apps := l.apps.Peek()
	resolved := resolveBindingTarget(target, apps, l.bindingCommandIDs())
	switch resolved.Kind {
	case bindingApp:
		if resolved.App < 0 || resolved.App >= len(apps) {
			return
		}
		app := apps[resolved.App]
		if l.hide != nil {
			l.hide()
		}
		l.recordBindingOpen("app:" + app.Path)
		if err := l.launch(app); err != nil {
			log.Printf("launching %s: %v", app.Name, err)
		}
	case bindingCommand:
		cmd := l.commandByID(resolved.Command)
		if cmd == nil {
			l.fireDynamicBinding(resolved.Command)
			return
		}
		// The app in front is the command's target (window layouts, paste),
		// not whatever was in front when the palette last opened.
		l.capturePreviousWindow()
		if cmd.keepOpen {
			if l.panel == nil || !l.panel.IsVisible() {
				l.show()
			}
		} else if l.hide != nil {
			l.hide()
		}
		l.recordBindingOpen(cmd.id)
		if err := cmd.run(); err != nil {
			log.Printf("command %s: %v", cmd.title, err)
		}
	}
}

// fireDynamicBinding runs a [Hotkeys] target saved as a layout:<name> or
// room:<name> command ID, which are not static palette commands.
func (l *launcher) fireDynamicBinding(id string) {
	lower := strings.ToLower(id)
	if strings.HasPrefix(lower, "layout:") {
		layouts := layLoad(filepath.Join(l.configDir, "layouts.ini"))
		idx := layFindByID(layouts, id)
		if idx < 0 {
			return
		}
		if l.hide != nil {
			l.hide()
		} else {
			l.hidePanel()
		}
		l.recordBindingOpen(layID(layouts[idx].Name))
		layoutsRunRestore(layouts[idx])
		return
	}
	if strings.HasPrefix(lower, "room:") {
		st := windowStateFor(l)
		st.reloadSettings()
		st.rooms = roomLoadRooms(st.roomsPath)
		idx := roomFindByID(st.rooms, id)
		if idx < 0 {
			return
		}
		if l.hide != nil {
			l.hide()
		} else {
			l.hidePanel()
		}
		l.recordBindingOpen(roomID(st.rooms[idx].Name))
		enterRoomAt(l, st, idx)
	}
}

func (l *launcher) recordBindingOpen(key string) {
	VisitOpen(l.table, key, "", l.now())
	if l.rankTick != nil {
		l.rankTick.Update(func(v int) int { return v + 1 })
	}
	if l.rankPath != "" {
		if err := SaveRanking(l.table, l.rankPath); err != nil {
			log.Print(err)
		}
	}
}

// ---- Aliases in search and favorites on the empty view ----

func (l *launcher) ensureAliasMap(apps []mygo.InstalledApp) {
	st := l.settings
	if st == nil {
		return
	}
	if len(st.aliases) == 0 {
		if st.aliasMap != nil {
			st.aliasMap = nil
		}
		st.aliasApps = nil
		st.builtAliasVersion = st.aliasVersion
		return
	}
	if st.builtAliasVersion == st.aliasVersion && st.aliasMap != nil &&
		len(st.aliasApps) == len(apps) && (len(apps) == 0 || &st.aliasApps[0] == &apps[0]) {
		return
	}
	m := make(map[string]SearchText, len(st.aliases))
	for _, a := range st.aliases {
		key, ok := resolveUserListTarget(a.Target, apps, l.commands)
		if !ok {
			continue
		}
		if _, exists := m[key]; exists {
			continue // the first alias listed wins
		}
		m[key] = Text(a.Name)
	}
	st.aliasMap = m
	st.aliasApps = apps
	st.builtAliasVersion = st.aliasVersion
}

func (l *launcher) hasFavorites() bool {
	return l.settings != nil && len(l.settings.favorites) > 0
}

func (l *launcher) prependFavorites(out []result) []result {
	st := l.settings
	if st == nil || len(st.favorites) == 0 || len(out) == 0 {
		return out
	}
	byKey := make(map[string]result, len(out))
	for _, r := range out {
		if _, exists := byKey[r.key]; !exists {
			byKey[r.key] = r
		}
	}
	apps := l.apps.Peek()
	seen := make(map[string]bool, len(st.favorites))
	var favs []result
	for _, target := range st.favorites {
		key, ok := resolveUserListTarget(target, apps, l.commands)
		if !ok || seen[key] {
			continue
		}
		r, ok := byKey[key]
		if !ok {
			continue
		}
		seen[key] = true
		r.section = ""
		favs = append(favs, r)
	}
	if len(favs) == 0 {
		return out
	}
	favs[0].section = "Favorites"
	res := make([]result, 0, len(out))
	res = append(res, favs...)
	firstApp, firstCmd := -1, -1
	for _, r := range out {
		if seen[r.key] {
			continue
		}
		r.section = ""
		switch r.kind {
		case kindApp:
			if firstApp < 0 {
				firstApp = len(res)
			}
		case kindCommand:
			if firstCmd < 0 {
				firstCmd = len(res)
			}
		}
		res = append(res, r)
	}
	if firstApp >= 0 {
		res[firstApp].section = "Applications"
	}
	if firstCmd >= 0 {
		res[firstCmd].section = "Commands"
	}
	return res
}

// rebuildCommands re-reads feature configuration (quicklinks, custom commands,
// fallbacks) and the command list after settings.ini changed.
func (l *launcher) rebuildCommands() {
	featureConfigs.Delete(l)
	l.commands = l.buildCommands()
	l.rankTick.Update(func(v int) int { return v + 1 })
}
