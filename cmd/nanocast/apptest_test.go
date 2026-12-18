package main

import (
	"os"
	"testing"

	"github.com/SergioJuniorCE/nanocast/internal/exthelper"
	"github.com/egoist/mygo"
	"github.com/egoist/mygo/apptest"
	"github.com/egoist/mygo/ui"
)

// TestMain runs every test inside the app on MyGo's fake desktop, so the
// app's real wiring (windows, tray, shortcuts, load/update) is exercised with
// no window on screen.
func TestMain(m *testing.M) {
	if os.Getenv("NANOCAST_EXT_HELPER") == "1" {
		os.Exit(exthelper.Run(os.Args[1:]))
	}
	os.Exit(apptest.Run(m))
}

// TestAppWiringHeadless drives the app lifecycle against the fake desktop:
// ready() creates the panel, registers the shortcut and tray, shows the
// panel; blur hides it; toggling shows it again with a cleared query.
func TestAppWiringHeadless(t *testing.T) {
	apptest.Reset()
	// Starting the launcher registers a global settings reload hook and
	// replaces the settings cache. Restore them when the test ends so later
	// tests are not reloaded into this destroyed panel.
	settingsMu.Lock()
	savedPath, savedText := settingsFilePath, settingsCacheText
	savedHooks := append([]func(){}, settingsReloadHooks...)
	settingsMu.Unlock()
	t.Cleanup(func() {
		settingsMu.Lock()
		settingsFilePath, settingsCacheText, settingsReloadHooks = savedPath, savedText, savedHooks
		settingsMu.Unlock()
	})
	dir := t.TempDir()
	onboardingMarkOnboarded(dir) // existing profile: the wizard stays closed
	l := newLauncherWith(dir)
	l.now = func() float64 { return 1700000000 }
	l.iconOf = func(mygo.InstalledApp) *ui.Bitmap { return nil }

	l.ready(false, false)
	if l.panel == nil {
		t.Fatal("ready did not create a panel")
	}
	// The panel's timers and icon worker post to the main thread, where a
	// frame of this panel would collide with later tests' ui.Testers (MyGo's
	// context stack is global), so the panel goes away with the test.
	t.Cleanup(func() {
		if l.hideTimer != nil {
			l.hideTimer.Stop()
		}
		if l.iconTimer != nil {
			l.iconTimer.Stop()
		}
		l.panel.Destroy()
		mygo.GlobalShortcut.Unregister(l.shortcut)
		l.tray.Destroy()
	})
	if title := l.panel.Title(); title != "NanoCast" {
		t.Errorf("panel title = %q", title)
	}
	if !l.panel.IsVisible() {
		t.Error("panel is not visible after ready")
	}
	if l.shortcut != "Alt+Space" {
		t.Errorf("shortcut = %q, want Alt+Space", l.shortcut)
	}
	if l.tray == nil {
		t.Error("no tray was created")
	}

	// Losing focus hides the panel, as clicking elsewhere should.
	l.panel.Blur()
	if l.panel.IsVisible() {
		t.Error("panel is still visible after blur")
	}

	// Toggling shows it again with a fresh query, then hides it.
	l.query.Set("stale")
	l.toggle()
	if !l.panel.IsVisible() {
		t.Error("panel did not show on toggle")
	}
	if q := l.query.Peek(); q != "" {
		t.Errorf("query after show = %q, want cleared", q)
	}
	l.toggle()
	if l.panel.IsVisible() {
		t.Error("panel did not hide on second toggle")
	}
}
