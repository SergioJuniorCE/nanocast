package main

import (
	"log"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

// onboardingDeps are the app services the onboarding wizard calls. The
// production implementation below is a local stand-in for the settings and
// Raycast-import owners; tests substitute a fake.
type onboardingDeps interface {
	ReadHotkey() string
	HotkeyNotice() string
	// SaveHotkey validates, saves and registers text, returning "" on
	// success or the inline error message to show under the keycaps.
	SaveHotkey(text string) string
	OpenAtLogin() bool
	SetOpenAtLogin(on bool) error
	// ImportRaycast runs the Raycast export import flow for path; an empty
	// path lets the flow show its own picker.
	ImportRaycast(path string) error
	TryHotkey()
	// Closed runs after the onboarded marker is written and the wizard closes.
	Closed()
}

type onboardingLauncherDeps struct{ l *launcher }

func newOnboardingLauncherDeps(l *launcher) onboardingDeps {
	return &onboardingLauncherDeps{l: l}
}

func (d *onboardingLauncherDeps) ReadHotkey() string {
	// shortcut: replace with settings.go hotkey API at merge
	if d.l == nil {
		return ""
	}
	return d.l.shortcut
}

func (d *onboardingLauncherDeps) HotkeyNotice() string {
	// shortcut: replace with settings.go hotkey warning API at merge
	if d.l == nil || d.l.shortcut == "" || d.l.shortcut == "Alt+Space" {
		return ""
	}
	return "Alt+Space is taken, so NanoCast is using " + d.l.shortcut + "."
}

func (d *onboardingLauncherDeps) SaveHotkey(text string) string {
	// shortcut: replace with settings.go hotkey API at merge (validate,
	// write [General] hotkey in place and re-register through applySettings)
	if text == "" {
		return "Not a hotkey NanoCast can read."
	}
	if _, err := ui.ParseKeyShortcut(text); err != nil {
		return "Not a hotkey NanoCast can read."
	}
	if d.l == nil {
		return "That hotkey couldn't be registered."
	}
	if d.l.shortcut == text {
		return ""
	}
	old := d.l.shortcut
	if old != "" {
		mygo.GlobalShortcut.Unregister(old)
	}
	if err := mygo.GlobalShortcut.Register(text, d.l.toggle); err != nil {
		if old != "" {
			_ = mygo.GlobalShortcut.Register(old, d.l.toggle)
		}
		return "That hotkey is taken by another app."
	}
	d.l.shortcut = text
	return ""
}

func (d *onboardingLauncherDeps) OpenAtLogin() bool {
	// shortcut: replace with settings.go start-at-login API at merge
	return mygo.App.OpenAtLogin()
}

func (d *onboardingLauncherDeps) SetOpenAtLogin(on bool) error {
	// shortcut: replace with settings.go start-at-login API at merge
	return mygo.App.SetOpenAtLogin(on)
}

func (d *onboardingLauncherDeps) ImportRaycast(path string) error {
	// shortcut: replace with the Raycast import owner's flow at merge
	log.Printf("onboarding: Raycast import flow not wired yet (%q)", path)
	return nil
}

func (d *onboardingLauncherDeps) TryHotkey() {
	// shortcut: replace with the launcher palette show hook at merge if it changes
	if d.l != nil {
		d.l.show()
	}
}

func (d *onboardingLauncherDeps) Closed() {
	// shortcut: replace with the launcher after-onboarding hook at merge if it changes
	if d.l != nil {
		d.l.show()
	}
}
