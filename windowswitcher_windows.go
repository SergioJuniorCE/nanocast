//go:build windows

package main

import "strings"

type windowSwitcherInfo struct {
	hwnd  uintptr
	title string
	app   string
}

// windowSwitcherSnapshot walks top-level windows in Z-order (Alt+Tab recency)
// and keeps those eligible under the Alt+Tab rules.
func windowSwitcherSnapshot() []windowSwitcherInfo {
	var out []windowSwitcherInfo
	descriptions := map[uint32]string{}
	winEnumWindows(func(hwnd uintptr) bool {
		var facts switchFacts
		facts.visible = winIsWindowVisible(hwnd)
		if !facts.visible {
			return true
		}
		facts.cloaked = winDwmCloaked(hwnd)
		ex := winGetStyle(hwnd, wlGWLExStyle)
		facts.toolWindow = ex&wlWSExToolWin != 0
		facts.appWindow = ex&wlWSExAppWin != 0
		facts.owned = winOwnedByAnother(hwnd)
		pid := winThreadProcessID(hwnd)
		facts.self = pid == winGetCurrentProcessID()
		title := winGetWindowText(hwnd)
		facts.hasTitle = title != ""
		if !switchEligible(facts) {
			return true
		}
		if strings.Trim(title, " \t\r\n") == "" {
			return true
		}
		app, ok := descriptions[pid]
		if !ok {
			app = winFileDescription(winProcessPath(pid))
			descriptions[pid] = app
		}
		out = append(out, windowSwitcherInfo{hwnd: hwnd, title: title, app: app})
		return true
	})
	return out
}

func windowFocusHandle(hwnd uintptr) {
	if !winIsWindow(hwnd) {
		return
	}
	if winIsIconic(hwnd) {
		winShowWindow(hwnd, wlSWRestore)
	}
	// While the palette still owns the foreground, since Windows refuses it
	// once hidden.
	winSetForegroundWindow(hwnd)
}
