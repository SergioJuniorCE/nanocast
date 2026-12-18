package main

import (
	"os"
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

// reloadSettings reads the two settings this feature group owns. The tiny INI
// reader is local so it can be swapped for settings.go once that lands.
func (st *windowState) reloadSettings() {
	st.windowSizes = wsParseSection(readINISection(st.settingsPath, "WindowSizes"))
	st.windowGap = readWindowGap(st.settingsPath)
}

// readINISection returns the lines of [section] joined with newlines. Section
// and key names compare case-blind, as GetPrivateProfileSection does.
func readINISection(path, section string) string {
	data, err := os.ReadFile(path)
	if err != nil {
		return ""
	}
	var lines []string
	in := false
	for _, raw := range strings.Split(strings.ReplaceAll(string(data), "\r\n", "\n"), "\n") {
		line := strings.TrimSpace(strings.TrimSuffix(raw, "\r"))
		if strings.HasPrefix(line, "[") && strings.HasSuffix(line, "]") {
			name := strings.TrimSpace(line[1 : len(line)-1])
			in = strings.EqualFold(name, section)
			continue
		}
		if in {
			lines = append(lines, line)
		}
	}
	return strings.Join(lines, "\n")
}

// readWindowGap reads [General] windowGap, clamped to 0..64 like NanoCast.
func readWindowGap(path string) int {
	value := 0
	for _, line := range strings.Split(readINISection(path, "General"), "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, ";") || strings.HasPrefix(line, "#") {
			continue
		}
		key, val, ok := strings.Cut(line, "=")
		if !ok || !strings.EqualFold(strings.TrimSpace(key), "windowGap") {
			continue
		}
		if n, err := strconv.Atoi(strings.TrimSpace(val)); err == nil {
			value = n
		}
	}
	return max(0, min(64, value))
}
