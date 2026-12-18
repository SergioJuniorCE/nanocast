//go:build windows

package main

var wlWinMemory = newWlMemory[uintptr](64)

// wlTargetWindow prefers the window remembered before the palette opened,
// falling back to the current foreground if it is gone.
func wlTargetWindow(l *launcher) uintptr {
	if h := l.previousWindow(); h != 0 && wmIsWindow(h) {
		return h
	}
	return winForegroundWindow()
}

func windowFocusPrevious(l *launcher) {
	if h := wlTargetWindow(l); h != 0 {
		wmSetForegroundWindow(h)
	}
}

func windowCloseHandle(l *launcher, hwnd uintptr) {
	if hwnd == 0 {
		hwnd = wlTargetWindow(l)
	}
	if wmIsWindow(hwnd) {
		winPostClose(hwnd)
	}
}

func windowMinimizeHandle(l *launcher, hwnd uintptr) {
	if hwnd == 0 {
		hwnd = wlTargetWindow(l)
	}
	if wmIsWindow(hwnd) {
		winShowWindow(hwnd, wlSWMinimize)
	}
}

func wlDisplays() []wlScreen {
	displays := winDisplays()
	out := make([]wlScreen, 0, len(displays))
	for _, d := range displays {
		out = append(out, wlScreen{ID: uintptr(len(out) + 1), Frame: d.frame, Work: d.work})
	}
	return out
}

func wlPerformImpl(l *launcher, command wlCommand, explicitTarget *wlRect) {
	hwnd := wlTargetWindow(l)
	if hwnd == 0 {
		return
	}
	hwnd = winGetAncestorRoot(hwnd)
	if !winIsWindowVisible(hwnd) || winIsIconic(hwnd) || winIsDesktopOrShell(hwnd) {
		return
	}
	if winThreadProcessID(hwnd) == winGetCurrentProcessID() {
		return
	}
	if winGetStyle(hwnd, wlGWLStyle)&wlWSThickFrame == 0 {
		return
	}

	// A maximized window's rect is the monitor; un-maximize first so layouts
	// start from its normal frame.
	if winIsZoomed(hwnd) {
		winShowWindow(hwnd, wlSWRestore)
	}

	screens := wlDisplays()
	if len(screens) == 0 {
		if work, ok := winNearestDisplayWork(hwnd); ok {
			screens = []wlScreen{{ID: hwnd, Frame: work, Work: work}}
		} else {
			return
		}
	}

	current := winVisibleBounds(hwnd)
	record := wlWinMemory.find(hwnd)
	drifted := record != nil && !wlApproximatelyEqual(current, record.Applied, wlDriftTolerance)
	var restore wlRect
	if record != nil && !drifted {
		restore = record.Restore
	} else {
		restore = current
	}
	if command == wlRestore && record == nil {
		return
	}
	var lastTile *wlCommand
	if record != nil && !drifted {
		lastTile = record.Tile
	}
	var targetVisible wlRect
	var tile *wlCommand
	if explicitTarget != nil {
		targetVisible = *explicitTarget
	} else {
		res, ok := wlPlacementFor(wlInput{Command: command, Frame: current, Screens: screens, Restore: &restore, LastTile: lastTile})
		if !ok {
			return
		}
		targetVisible = res.Rect
		tile = res.Tile
	}

	windowRect, _ := winGetWindowRect(hwnd)
	ext, ok := winDwmBounds(hwnd)
	if !ok {
		ext = windowRect
	}
	target := wlWindowRectFor(targetVisible, windowRect, ext)
	if !winSetWindowPos(hwnd, 0, target.Left, target.Top, wlWidth(target), wlHeight(target), wlSWPNoZOrder|wlSWPNoActivate) {
		return
	}
	wlWinMemory.commit(hwnd, restore, winVisibleBounds(hwnd), tile)
}

func windowPerformPreset(l *launcher, preset wsPreset) {
	hwnd := wlTargetWindow(l)
	if hwnd == 0 {
		return
	}
	work, ok := winNearestDisplayWork(winGetAncestorRoot(hwnd))
	if !ok {
		return
	}
	target := wsResolve(preset, work)
	wlPerformImpl(l, wlCenter, &target)
}
