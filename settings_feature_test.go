package main

import (
	"errors"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"

	"github.com/egoist/mygo"
)

type fakeHotkeys struct {
	registered   map[string]func()
	taken        map[string]bool
	unregistered []string
	winTaps      int
	winStops     int
}

func (f *fakeHotkeys) install(l *launcher) {
	if f.registered == nil {
		f.registered = map[string]func(){}
	}
	st := l.settings
	st.registerHotkey = func(acc string, fn func()) error {
		if f.taken[acc] || f.registered[acc] != nil {
			return errors.New("taken")
		}
		f.registered[acc] = fn
		return nil
	}
	st.unregisterHotkey = func(acc string) {
		f.unregistered = append(f.unregistered, acc)
		delete(f.registered, acc)
	}
	st.startWinTap = func(fn func()) error {
		if f.taken["Win"] {
			return errors.New("Win taken")
		}
		f.winTaps++
		return nil
	}
	st.stopWinTap = func() { f.winStops++ }
}

func TestLauncherHotkeySettingAndFallback(t *testing.T) {
	l := testLauncher(t)
	fake := &fakeHotkeys{taken: map[string]bool{}}
	fake.install(l)

	// Unset uses the first fallback.
	l.registerLauncherHotkey()
	if l.shortcut != "Alt+Space" || fake.registered["Alt+Space"] == nil {
		t.Errorf("default shortcut = %q registered=%v", l.shortcut, fake.registered)
	}

	// Configured hotkey wins.
	if err := setSetting("General", "hotkey", "Ctrl+Shift+Space"); err != nil {
		t.Fatal(err)
	}
	l.registerLauncherHotkey()
	if l.shortcut != "Ctrl+Shift+Space" || fake.registered["Ctrl+Shift+Space"] == nil {
		t.Errorf("configured shortcut = %q registered=%v", l.shortcut, fake.registered)
	}
	if fake.registered["Alt+Space"] != nil {
		t.Error("old fallback still registered")
	}

	// A taken configured hotkey falls back to the built-in list.
	fake.taken["Ctrl+Alt+Space"] = true
	if err := setSetting("General", "hotkey", "Ctrl+Alt+Space"); err != nil {
		t.Fatal(err)
	}
	l.registerLauncherHotkey()
	if l.shortcut != "Alt+Space" || fake.registered["Alt+Space"] == nil {
		t.Errorf("fallback shortcut = %q registered=%v", l.shortcut, fake.registered)
	}

	// Unreadable configured hotkey also falls back.
	if err := setSetting("General", "hotkey", "Hyper+Space"); err != nil {
		t.Fatal(err)
	}
	l.registerLauncherHotkey()
	if l.shortcut != "Alt+Space" {
		t.Errorf("invalid setting shortcut = %q", l.shortcut)
	}

	// Win alone uses the low-level listener rather than RegisterHotKey.
	if err := setSetting("General", "hotkey", "Win"); err != nil {
		t.Fatal(err)
	}
	l.registerLauncherHotkey()
	if l.shortcut != "Win" || fake.winTaps != 1 || len(fake.registered) != 0 {
		t.Errorf("Win tap shortcut = %q taps=%d registered=%v", l.shortcut, fake.winTaps, fake.registered)
	}
	fake.taken["Win"] = true
	l.registerLauncherHotkey()
	if l.shortcut != "Alt+Space" || fake.winStops != 1 {
		t.Errorf("Win tap fallback = %q stops=%d", l.shortcut, fake.winStops)
	}
}

func TestBindingsRegistrationAndFire(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	fake := &fakeHotkeys{taken: map[string]bool{}}
	fake.install(l)
	st := l.settings
	st.hotkeysActive = true

	launched := 0
	hidden := 0
	quit := 0
	l.launch = func(app mygo.InstalledApp) error {
		if app.Name != "Calculator" {
			t.Errorf("launched %q", app.Name)
		}
		launched++
		return nil
	}
	l.hide = func() { hidden++ }
	l.quit = func() { quit++ }

	if err := setSetting("Hotkeys", "Ctrl+Alt+T", "Calculator"); err != nil {
		t.Fatal(err)
	}
	if err := setSetting("Hotkeys", "Ctrl+Alt+C", "command:quit"); err != nil {
		t.Fatal(err)
	}
	l.registerBindings()
	fn := fake.registered["Ctrl+Alt+T"]
	if fn == nil || fake.registered["Ctrl+Alt+C"] == nil {
		t.Fatalf("bindings registered = %v", fake.registered)
	}
	fn()
	if launched != 1 || hidden != 1 {
		t.Errorf("app binding launched=%d hidden=%d", launched, hidden)
	}
	if l.table["app:/Calculator"] == nil {
		t.Errorf("app binding did not record open: %v", l.table)
	}
	fake.registered["Ctrl+Alt+C"]()
	if quit != 1 || hidden != 2 {
		t.Errorf("command binding quit=%d hidden=%d", quit, hidden)
	}

	// Reload unregisters the old bindings and registers the new settings.
	if err := setSetting("Hotkeys", "Ctrl+Alt+T", ""); err != nil { // empty target is invalid
		t.Fatal(err)
	}
	l.applyReloadedSettings()
	if fake.registered["Ctrl+Alt+T"] != nil || fake.registered["Alt+Space"] == nil {
		t.Errorf("after reload registered = %v", fake.registered)
	}
	if fake.registered["Ctrl+Alt+C"] == nil {
		t.Error("command binding missing after reload")
	}
}

func TestAliasesInSearch(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())

	if err := setSetting("Aliases", "zz", "Visual Studio Code"); err != nil {
		t.Fatal(err)
	}
	if err := setSetting("Aliases", "aa", "Visual Studio Code"); err != nil {
		t.Fatal(err)
	}
	if err := setSetting("Aliases", "q", "command:quit"); err != nil {
		t.Fatal(err)
	}
	l.applySettings()

	l.query.Set("zz")
	rs := l.filterResults()
	if len(rs) == 0 || rs[0].title != "Visual Studio Code" {
		t.Errorf("alias query = %v", titleList(rs))
	}
	// The first alias listed for an entry is the one used.
	l.query.Set("aa")
	if rs := l.filterResults(); slices.Contains(titleList(rs), "Visual Studio Code") {
		t.Errorf("second alias was also used: %v", titleList(rs))
	}
	// Alias prefix outranks an ordinary title match.
	if err := setSetting("Aliases", "editor", "Calculator"); err != nil {
		t.Fatal(err)
	}
	l.applySettings()
	l.query.Set("edit")
	if rs := l.filterResults(); len(rs) == 0 || rs[0].title != "Calculator" {
		t.Errorf("alias prefix ranking = %v", titleList(rs))
	}
	// Aliases resolve command IDs too.
	l.query.Set("q")
	if rs := l.filterResults(); len(rs) == 0 || rs[0].key != "command:quit" {
		t.Errorf("command alias query = %v", titleList(rs))
	}
}

func TestFavoritesFirstOnEmptyQuery(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	if err := setSetting("Favorites", "2", "Calculator"); err != nil {
		t.Fatal(err)
	}
	if err := setSetting("Favorites", "1", "Visual Studio Code"); err != nil {
		t.Fatal(err)
	}
	if err := setSetting("Favorites", "3", "command:quit"); err != nil {
		t.Fatal(err)
	}
	l.applySettings()
	l.query.Set("")
	rs := l.filterResults()
	if len(rs) < 3 {
		t.Fatalf("empty query = %v", titleList(rs))
	}
	if rs[0].section != "Favorites" || rs[0].title != "Visual Studio Code" ||
		rs[1].title != "Calculator" || rs[2].title != "Quit NanoCast" {
		t.Errorf("favorites = %v (%+v, %+v, %+v)", titleList(rs[:3]), rs[0], rs[1], rs[2])
	}
	if rs[1].section != "" || rs[2].section != "" {
		t.Errorf("repeated Favorites label: %q %q", rs[1].section, rs[2].section)
	}
	seenVSC, seenCalc := 0, 0
	for _, r := range rs[3:] {
		if r.key == "app:/Visual Studio Code" {
			seenVSC++
		}
		if r.key == "app:/Calculator" {
			seenCalc++
		}
	}
	if seenVSC != 0 || seenCalc != 0 {
		t.Errorf("favorites repeated later: %v", titleList(rs))
	}
}

func TestLauncherWritesSettingsTemplate(t *testing.T) {
	l := testLauncher(t)
	data, err := os.ReadFile(filepath.Join(l.configDir, "settings.ini"))
	if err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(string(data), "[Hotkeys]") || !strings.Contains(string(data), "[Favorites]") {
		t.Errorf("settings template missing sections")
	}
	// Reloading from disk picks up external edits without a listener when the
	// feature has not started.
	if err := os.WriteFile(filepath.Join(l.configDir, "settings.ini"),
		[]byte("[Aliases]\r\nzz=Calculator\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l.reloadSettings()
	l.apps.Set(installed())
	l.query.Set("zz")
	if rs := l.filterResults(); len(rs) == 0 || rs[0].title != "Calculator" {
		t.Errorf("reloadSettings alias query = %v", titleList(rs))
	}
}

func TestQuicklinkAppearsAfterSettingsReload(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	if err := setSetting("Quicklinks", "Zebra Docs", "https://example.com/{query}"); err != nil {
		t.Fatal(err)
	}
	l.applyReloadedSettings()
	l.query.Set("zebra docs")
	if !slices.Contains(titleList(l.filterResults()), "Zebra Docs") {
		t.Errorf("quicklink missing after reload: %v", titleList(l.filterResults()))
	}
}

func TestLauncherHotkeyNoticeAndNoFallback(t *testing.T) {
	l := testLauncher(t)
	fake := &fakeHotkeys{taken: map[string]bool{}}
	fake.install(l)

	// Both built-in fallbacks taken: no hotkey, no Alt+Shift+Space third choice.
	fake.taken["Alt+Space"] = true
	fake.taken["Ctrl+Alt+Space"] = true
	l.registerLauncherHotkey()
	if l.shortcut != "" || len(fake.registered) != 0 {
		t.Fatalf("no fallback: shortcut=%q registered=%v", l.shortcut, fake.registered)
	}
	if got := l.settings.hotkeyNotice; got != "Alt+Space and Ctrl+Alt+Space are taken by other apps. Pick another shortcut, or open NanoCast from the tray." {
		t.Errorf("no-hotkey notice = %q", got)
	}

	// A saved hotkey that another app holds falls back with a notice naming it.
	delete(fake.taken, "Alt+Space")
	if err := setSetting("General", "hotkey", "Ctrl+Alt+Space"); err != nil {
		t.Fatal(err)
	}
	l.registerLauncherHotkey()
	if l.shortcut != "Alt+Space" {
		t.Fatalf("fallback shortcut = %q", l.shortcut)
	}
	if got := l.settings.hotkeyNotice; got != `"Ctrl+Alt+Space" isn't available, so NanoCast is using Alt+Space for now.` {
		t.Errorf("saved-unavailable notice = %q", got)
	}

	// Unset Alt+Space taken uses Ctrl+Alt+Space with the Alt+Space notice.
	delete(fake.taken, "Ctrl+Alt+Space")
	fake.taken["Alt+Space"] = true
	if err := setSetting("General", "hotkey", ""); err != nil {
		t.Fatal(err)
	}
	l.registerLauncherHotkey()
	if l.shortcut != "Ctrl+Alt+Space" {
		t.Fatalf("unset fallback = %q", l.shortcut)
	}
	if got := l.settings.hotkeyNotice; got != "Alt+Space is taken, so NanoCast is using Ctrl+Alt+Space." {
		t.Errorf("Alt+Space notice = %q", got)
	}
}

func TestHotkeyFreeAndSettingsHook(t *testing.T) {
	savedHook := settingsUIHotkeyFreeHook
	savedChanged := settingsUISettingsChangedHook
	t.Cleanup(func() {
		settingsUIHotkeyFreeHook = savedHook
		settingsUISettingsChangedHook = savedChanged
	})
	l := testLauncher(t)
	fake := &fakeHotkeys{taken: map[string]bool{}}
	fake.install(l)
	l.registerLauncherHotkey() // Alt+Space

	if !l.hotkeyFree("Alt+Space") {
		t.Error("current launcher hotkey reported taken")
	}
	if !l.hotkeyFree("Win") {
		t.Error("Win-only reported taken")
	}
	if l.hotkeyFree("Hyper+Space") {
		t.Error("unreadable hotkey reported free")
	}
	if !l.hotkeyFree("Ctrl+Alt+K") {
		t.Error("free hotkey reported taken")
	}
	if len(fake.registered) != 1 || fake.registered["Alt+Space"] == nil {
		t.Errorf("probe left a registration: %v", fake.registered)
	}
	fake.taken["Ctrl+Alt+K"] = true
	if l.hotkeyFree("Ctrl+Alt+K") {
		t.Error("taken hotkey reported free")
	}
	if err := setSetting("General", "clipboardHotkey", "Alt+Shift+V"); err != nil {
		t.Fatal(err)
	}
	fake.taken["Alt+Shift+V"] = true
	if !l.hotkeyFree("Alt+Shift+V") {
		t.Error("clipboard hotkey reported taken")
	}

	// initSettings wired the Settings window's hooks to this launcher.
	if settingsUIHotkeyFreeHook("Ctrl+Alt+K") {
		t.Error("settings hotkey hook accepted a taken hotkey")
	}
	if !settingsUIHotkeyFreeHook("Ctrl+Alt+J") {
		t.Error("settings hotkey hook rejected a free hotkey")
	}
	if err := setSetting("Aliases", "zz", "Calculator"); err != nil {
		t.Fatal(err)
	}
	settingsUISettingsChangedHook()
	l.apps.Set(installed())
	l.query.Set("zz")
	if rs := l.filterResults(); len(rs) == 0 || rs[0].title != "Calculator" {
		t.Errorf("settings changed hook did not apply settings: %v", titleList(rs))
	}
}

func TestBindingsResolveLayoutsAndRooms(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	fake := &fakeHotkeys{taken: map[string]bool{}}
	fake.install(l)
	l.settings.hotkeysActive = true
	layout := layLayout{Name: "Office", Entries: []layEntry{{
		App: "notepad.exe", Work: wlRect{Left: 0, Top: 0, Right: 100, Bottom: 100}, X1: 1, Y1: 1,
	}}}
	if !laySave([]layLayout{layout}, filepath.Join(l.configDir, "layouts.ini")) {
		t.Fatal("could not write layouts.ini")
	}
	roomVal := room{Name: "Design", Windows: []roomWindow{{
		App: "notepad.exe", AppName: "Notepad", UnitFrame: roomUnitFrame{Width: 1, Height: 1},
	}}}
	if !roomSaveRooms([]room{roomVal}, filepath.Join(l.configDir, "rooms.ini")) {
		t.Fatal("could not write rooms.ini")
	}
	if err := setSetting("Hotkeys", "Ctrl+Alt+L", "layout:Office"); err != nil {
		t.Fatal(err)
	}
	if err := setSetting("Hotkeys", "Ctrl+Alt+R", "room:Design"); err != nil {
		t.Fatal(err)
	}
	l.registerBindings()
	if fake.registered["Ctrl+Alt+L"] == nil || fake.registered["Ctrl+Alt+R"] == nil {
		t.Fatalf("layout/room bindings not registered: %v", fake.registered)
	}
	ids := l.bindingCommandIDs()
	for _, want := range []string{"layout:Office", "room:Design"} {
		found := false
		for _, id := range ids {
			if id == want {
				found = true
				break
			}
		}
		if !found {
			t.Errorf("bindingCommandIDs missing %q: %v", want, ids)
		}
	}
}

func TestReloadSettingsAppliesImmediately(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	fake := &fakeHotkeys{taken: map[string]bool{}}
	fake.install(l)
	l.settings.hotkeysActive = true
	l.registerLauncherHotkey()
	path := filepath.Join(l.configDir, "settings.ini")
	if err := os.WriteFile(path, []byte("[Aliases]\r\nzz=Calculator\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l.reloadSettings()
	l.query.Set("zz")
	if rs := l.filterResults(); len(rs) == 0 || rs[0].title != "Calculator" {
		t.Fatalf("setup alias = %v", titleList(rs))
	}
	// Reloading from disk applies aliases, bindings and hotkeys synchronously.
	if err := os.WriteFile(path,
		[]byte("[Aliases]\r\nqq=Calculator\r\n[Hotkeys]\r\nCtrl+Alt+T=Calculator\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l.reloadSettings()
	if fake.registered["Ctrl+Alt+T"] == nil {
		t.Errorf("binding not registered after reloadSettings: %v", fake.registered)
	}
	l.query.Set("qq")
	if rs := l.filterResults(); len(rs) == 0 || rs[0].title != "Calculator" {
		t.Errorf("alias not applied after reloadSettings: %v", titleList(rs))
	}
}
