package main

import (
	"log"
	"strings"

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
	if d.l == nil || d.l.settings == nil {
		return ""
	}
	return d.l.settings.hotkeyNotice
}

// hotkeyTextFromShortcut turns a shortcut recorder accelerator ("Super+Shift+K",
// "Escape") into the C++ settings.ini spelling ("Win+Shift+K", "Esc").
func hotkeyTextFromShortcut(text string) (string, bool) {
	text = strings.TrimSpace(text)
	if text == "" {
		return "", false
	}
	if k, err := ui.ParseKeyShortcut(text); err == nil && !k.IsZero() {
		if converted := formatSUIHotkey(k.Mods, k.Key); converted != "" {
			if _, ok := parseHotkey(converted); ok {
				return converted, true
			}
		}
	}
	if key, ok := parseHotkey(text); ok {
		if formatted := formatHotkey(key.Mods, key.VK); formatted != "" {
			return formatted, true
		}
		return text, true
	}
	return "", false
}

func (d *onboardingLauncherDeps) SaveHotkey(text string) string {
	if d.l == nil {
		return "That hotkey couldn't be registered."
	}
	canon, ok := hotkeyTextFromShortcut(text)
	if !ok {
		return "Not a hotkey NanoCast can read."
	}
	key, _ := parseHotkey(canon)
	if clipboardHistoryEnabled(d.l) {
		clip := strings.TrimSpace(settingString("General", "clipboardHotkey", ""))
		clip = strings.Trim(clip, "\"'")
		if ck, ok := parseHotkey(clip); ok && ck == key {
			return "Already used by Clipboard History."
		}
	}
	if !d.l.hotkeyFree(canon) {
		return "That hotkey is taken by another app."
	}
	if err := setSetting("General", "hotkey", canon); err != nil {
		return "Couldn't write settings.ini."
	}
	d.l.registerLauncherHotkey()
	if !strings.EqualFold(d.l.shortcut, canon) {
		return "That hotkey couldn't be registered."
	}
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
