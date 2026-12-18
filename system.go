package main

import (
	"math"
	"strings"
)

// System commands ported from NanoCast's src/system.h. Pure logic (which
// actions confirm, dark-mode flip, volume grid) plus thin platform calls in
// system_windows.go / system_other.go.
type systemAction struct {
	name           string
	id             string
	run            func()
	enabled        func() bool
	confirms       bool
	confirmTitle   string
	confirmMessage string
}

// confirmEnabled reads [General] confirmSystemCommands: on unless explicitly
// 0/off/false/no.
func confirmEnabled(value string) bool {
	v := strings.ToLower(strings.TrimSpace(value))
	if v == "" {
		return true
	}
	return v != "0" && v != "off" && v != "false" && v != "no"
}

// flippedTheme maps the AppsUseLightTheme DWORD to its opposite: 1 light, 0 dark.
func flippedTheme(lightTheme uint32) uint32 {
	if lightTheme != 0 {
		return 0
	}
	return 1
}

const volumeSteps = 20

func volumeClamped(level float64) float64 {
	return math.Max(0, math.Min(level, 1))
}

func volumeStepped(level float64, up bool) float64 {
	line := math.Round(volumeClamped(level) * volumeSteps)
	if up {
		line++
	} else {
		line--
	}
	return volumeClamped(line / volumeSteps)
}

func systemAlways() bool { return true }

var systemActionList = []systemAction{
	{name: "Lock Screen", id: "nanocast:lock-screen", run: lockScreen, enabled: systemAlways, confirms: false},
	{name: "Sleep", id: "nanocast:sleep", run: sleepPC, enabled: sleepEnabled, confirms: false},
	{name: "Hibernate", id: "nanocast:hibernate", run: hibernatePC, enabled: hibernateEnabled, confirms: false},
	{name: "Shut Down", id: "nanocast:shut-down", run: shutDownPC, enabled: systemAlways, confirms: true,
		confirmTitle: "Shut down this PC?", confirmMessage: "Applications with unsaved changes may ask you to save."},
	{name: "Restart", id: "nanocast:restart", run: restartPC, enabled: systemAlways, confirms: true,
		confirmTitle: "Restart this PC?", confirmMessage: "Applications with unsaved changes may ask you to save."},
	{name: "Sign Out", id: "nanocast:sign-out", run: signOutPC, enabled: systemAlways, confirms: true,
		confirmTitle: "Sign out now?", confirmMessage: "Applications with unsaved changes may ask you to save."},
	{name: "Empty Recycle Bin", id: "nanocast:empty-recycle-bin", run: emptyRecycleBin, enabled: systemAlways, confirms: true,
		confirmTitle: "Empty Recycle Bin?", confirmMessage: "The items in the Recycle Bin will be permanently deleted."},
	{name: "Show Desktop", id: "nanocast:show-desktop", run: showDesktop, enabled: systemAlways, confirms: false},
	{name: "Toggle Mute", id: "nanocast:toggle-mute", run: toggleMute, enabled: systemAlways, confirms: false},
	{name: "Turn Volume Up", id: "nanocast:volume-up", run: volumeUp, enabled: systemAlways, confirms: false},
	{name: "Turn Volume Down", id: "nanocast:volume-down", run: volumeDown, enabled: systemAlways, confirms: false},
	{name: "Toggle Dark Mode", id: "nanocast:toggle-dark-mode", run: toggleDarkMode, enabled: systemAlways, confirms: false},
	{name: "Open Windows Settings", id: "nanocast:open-windows-settings", run: openWindowsSettings, enabled: systemAlways, confirms: false},
	{name: "Turn Off Display", id: "nanocast:turn-off-display", run: turnOffDisplay, enabled: systemAlways, confirms: false},
}

func systemShouldConfirm(a systemAction, confirmSetting string) bool {
	return a.confirms && confirmEnabled(confirmSetting)
}

// systemConfirmSetting reads [General] confirmSystemCommands from the
// settings.go cache, matching the C++ launcher's applySettings().
func systemConfirmSetting() string {
	return settingString("General", "confirmSystemCommands", "")
}

func systemCommands(l *launcher) []command {
	var out []command
	for _, action := range systemActionList {
		if action.enabled != nil && !action.enabled() {
			continue
		}
		a := action
		out = append(out, command{
			id:    a.id,
			title: a.name,
			run: func() error {
				if systemShouldConfirm(a, systemConfirmSetting()) && !confirmSystem(a.confirmTitle, a.confirmMessage) {
					return nil
				}
				a.run()
				return nil
			},
		})
	}
	return out
}

func init() {
	registerFeature(feature{name: "system", commands: systemCommands})
}
