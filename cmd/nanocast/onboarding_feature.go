package main

import (
	"path/filepath"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

var onboardingCommandIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3l1.9 5.1L19 10l-5.1 1.9L12 17l-1.9-5.1L5 10l5.1-1.9Z"/><path d="M19 15l.9 2.1L22 18l-2.1.9L19 21l-.9-2.1L16 18l2.1-.9Z"/></svg>`))

var (
	onboardingHost   *launcher
	onboardingWizard *onboarding
)

func init() {
	registerFeature(feature{
		name: "onboarding",
		commands: func(l *launcher) []command {
			return []command{{
				id:       "command:onboarding",
				title:    "Onboarding…",
				keywords: "welcome setup wizard tour first run raycast shortcut",
				icon:     onboardingCommandIcon,
				run: func() error {
					openOnboardingFor(l)
					return nil
				},
			}}
		},
		start: func(l *launcher) { startOnboardingFeature(l) },
		trayItems: func(*launcher) []*mygo.MenuItem {
			return []*mygo.MenuItem{{Label: "Welcome to NanoCast", Click: func(*mygo.MenuItem, *mygo.Window) { openOnboarding() }}}
		},
	})
}

func startOnboardingFeature(l *launcher) {
	if l == nil {
		return
	}
	onboardingHost = l
	settingsPath := filepath.Join(l.configDir, "settings.ini")
	if onboardingNeeded(settingsPath, l.configDir) {
		onboardingBegin(l.configDir)
		openOnboardingFor(l)
	}
}

// openOnboarding opens the wizard for the launcher's profile, or brings an
// already open wizard to the front. Settings and the tray call this.
func openOnboarding() {
	if onboardingHost == nil {
		return
	}
	openOnboardingFor(onboardingHost)
}

func onboardingOpen() bool { return onboardingWizard != nil }

func openOnboardingFor(l *launcher) {
	if l == nil {
		return
	}
	onboardingHost = l
	if onboardingWizard != nil {
		if w := onboardingWizard.win; w != nil {
			w.Show()
			w.Focus()
		}
		return
	}
	state := newOnboarding(l.configDir, newOnboardingLauncherDeps(l))
	state.closeWindow = func() {
		if state.win != nil {
			state.win.Close()
		}
	}
	win := mygo.NewWindow(mygo.WindowOptions{
		Title:           "Welcome to NanoCast",
		UseContentSize:  true,
		Width:           onboardingWidth,
		Height:          onboardingHeight,
		DisableResize:   true,
		BackgroundColor: "#18181b",
		Content:         ui.View(state.view),
	})
	state.win = win
	win.OnClose(func(e *mygo.CloseEvent) {
		// Quitting the app halfway leaves the pending marker so the next
		// launch starts the wizard again; closing the window finishes it.
		if !e.Quitting {
			state.finish()
		}
	})
	win.OnClosed(func() {
		if onboardingWizard == state {
			onboardingWizard = nil
		}
	})
	onboardingWizard = state
	win.Show()
	win.Focus()
}
