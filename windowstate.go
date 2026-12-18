package main

import (
	"path/filepath"
	"strconv"
	"strings"
	"sync"
)

// windowState is the per-launcher state of the window management feature
// (window commands, layouts and rooms). One palette runs per process, but
// tests build several launchers, so state hangs off the launcher pointer.
type windowState struct {
	l *launcher

	settingsPath string
	layoutsPath  string
	roomsPath    string
	ledgerPath   string
	minimumsPath string
	windowGap    int
	windowSizes  []wsPreset

	layouts     []layLayout
	layoutDraft layLayout

	rooms       []room
	ledger      roomLedger
	minimums    roomMinStore
	currentRoom string
	picker      roomPickerState
}

var windowStates sync.Map // *launcher -> *windowState

func windowStateFor(l *launcher) *windowState {
	if v, ok := windowStates.Load(l); ok {
		return v.(*windowState)
	}
	st := &windowState{
		l:            l,
		settingsPath: filepath.Join(l.configDir, "settings.ini"),
		layoutsPath:  filepath.Join(l.configDir, "layouts.ini"),
		roomsPath:    filepath.Join(l.configDir, "rooms.ini"),
		ledgerPath:   filepath.Join(l.configDir, "room-parking.ini"),
		minimumsPath: filepath.Join(l.configDir, "room-minimums.ini"),
	}
	st.reloadSettings()
	actual, _ := windowStates.LoadOrStore(l, st)
	return actual.(*windowState)
}

// reloadSettings reads the two settings this feature group owns from the
// shared settings.go cache (including UTF-16 settings.ini files).
func (st *windowState) reloadSettings() {
	st.windowSizes = wsParseSection(settingSectionText("WindowSizes"))
	st.windowGap = windowGapSetting()
}

// windowGapSetting reads [General] windowGap, clamped to 0..64 like NanoCast.
func windowGapSetting() int {
	value, err := strconv.Atoi(strings.TrimSpace(settingString("General", "windowGap", "0")))
	if err != nil {
		value = 0
	}
	return max(0, min(64, value))
}
