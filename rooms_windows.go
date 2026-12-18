//go:build windows

package main

import (
	"math"
	"slices"
	"strings"
	"time"
)

func roomDisplayFromWin(d winDisplay) roomDisplay {
	return roomDisplay{Device: d.device, Frame: d.frame, Work: d.work}
}

func roomConnectedDisplays() []roomDisplay {
	displays := winDisplays()
	out := make([]roomDisplay, 0, len(displays))
	for _, d := range displays {
		out = append(out, roomDisplayFromWin(d))
	}
	return out
}

func roomCursorDisplay() (roomDisplay, bool) {
	x, y, ok := winCursorPoint()
	if !ok {
		return roomDisplay{}, false
	}
	displays := winDisplays()
	if len(displays) == 0 {
		return roomDisplay{}, false
	}
	best := 0
	bestDist := int64(math.MaxInt64)
	for i, d := range displays {
		if x >= d.frame.Left && x < d.frame.Right && y >= d.frame.Top && y < d.frame.Bottom {
			return roomDisplayFromWin(d), true
		}
		cx := min(max(x, d.frame.Left), d.frame.Right)
		cy := min(max(y, d.frame.Top), d.frame.Bottom)
		dx, dy := int64(x-cx), int64(y-cy)
		dist := dx*dx + dy*dy
		if dist < bestDist {
			bestDist = dist
			best = i
		}
	}
	return roomDisplayFromWin(displays[best]), true
}

func roomIsFullScreenWindow(hwnd uintptr, frame wlRect) bool {
	if winIsIconic(hwnd) || winIsZoomed(hwnd) {
		return false
	}
	d, ok := winNearestDisplay(hwnd)
	if !ok {
		return false
	}
	screen := d.frame
	return frame.Left <= screen.Left && frame.Top <= screen.Top &&
		frame.Right >= screen.Right && frame.Bottom >= screen.Bottom
}

func roomSnapshotWindows() []roomLiveWindow {
	var out []roomLiveWindow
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
		if winIsDesktopOrShell(hwnd) {
			return true
		}
		if strings.EqualFold(winGetClassName(hwnd), "Windows.UI.Core.CoreWindow") {
			return true
		}
		if strings.Trim(title, " \t\r\n") == "" {
			return true
		}
		window := roomLiveWindow{Hwnd: uint64(hwnd)}
		window.App = winProcessPath(pid)
		window.AppID = winAppUserModelID(hwnd)
		window.AppName = winFileDescription(window.App)
		if window.AppName == "" {
			window.AppName = window.AppID
		}
		window.Title = title
		window.Minimized = winIsIconic(hwnd)
		window.Maximized = winIsZoomed(hwnd)
		window.Frame = winVisibleBounds(hwnd)
		if window.Minimized || window.Maximized {
			if wp, ok := winGetWindowPlacement(hwnd); ok {
				normal := wp.RcNormalPosition.toWl()
				if wlWidth(normal) > 0 && wlHeight(normal) > 0 {
					window.Frame = normal
				}
			}
		}
		if wlWidth(window.Frame) < 100 || wlHeight(window.Frame) < 60 {
			return true
		}
		if roomIsFullScreenWindow(hwnd, window.Frame) {
			return true
		}
		out = append(out, window)
		return true
	})
	return out
}

func roomSetVisibleFrame(hwnd uintptr, visibleTarget wlRect) bool {
	if !winIsWindow(hwnd) {
		return false
	}
	windowRect, ok := winGetWindowRect(hwnd)
	if !ok {
		return false
	}
	ext, extOK := winDwmBounds(hwnd)
	if !extOK {
		ext = windowRect
	}
	target := wlWindowRectFor(visibleTarget, windowRect, ext)
	return winSetWindowPos(hwnd, 0, target.Left, target.Top, wlWidth(target), wlHeight(target),
		wlSWPNoZOrder|wlSWPNoActivate)
}

func roomPlaceWindowInRoom(hwnd uintptr, target wlRect) {
	if !winIsWindow(hwnd) {
		return
	}
	if winIsIconic(hwnd) || winIsZoomed(hwnd) {
		winShowWindow(hwnd, wlSWRestore)
	}
	roomSetVisibleFrame(hwnd, target)
}

func roomLaunchWindow(w roomWindow) bool {
	return layLaunchEntry(layEntry{App: w.App, AppID: w.AppID})
}

func roomShowStateCode(entry roomLedgerEntry) uintptr {
	if entry.State == 2 {
		return wlSWShowMinimized
	}
	if entry.State == 1 {
		return wlSWShowMaximized
	}
	return wlSWShow
}

func roomUnparkEntry(ledger *roomLedger, entry roomLedgerEntry, ledgerPath string, screens []wlRect) bool {
	hwnd := uintptr(entry.Hwnd)
	if !winIsWindow(hwnd) { // its app quit, nothing left to bring home
		ledger.forget([]uint64{entry.Hwnd}, ledgerPath)
		return true
	}
	pid := winThreadProcessID(hwnd)
	app := winProcessPath(pid)
	appId := winAppUserModelID(hwnd)
	if !roomProcessMatches(entry, app, appId) { // handle was reused by another app
		ledger.forget([]uint64{entry.Hwnd}, ledgerPath)
		return true
	}
	home := roomReturnFrame(entry.Frame, screens)
	if winIsIconic(hwnd) {
		winShowWindow(hwnd, wlSWRestore)
	}
	wasZoomed := entry.State == 1
	if winIsZoomed(hwnd) {
		winShowWindow(hwnd, wlSWRestore)
	}
	roomSetVisibleFrame(hwnd, home)
	now := winVisibleBounds(hwnd)
	landed := absInt(now.Left-home.Left) <= 16 && absInt(now.Top-home.Top) <= 16
	if landed && wasZoomed {
		winShowWindow(hwnd, wlSWShowMaximized)
	}
	if landed {
		ledger.forget([]uint64{entry.Hwnd}, ledgerPath)
	}
	return landed
}

func roomRestoreLedger(ledger *roomLedger, ledgerPath string) int {
	if len(ledger.Entries) == 0 {
		return 0
	}
	entries := slices.Clone(ledger.Entries)
	var done []uint64
	// Hidden windows first, so a just-unhidden app can be moved home right after.
	for _, e := range entries {
		if !e.Hidden {
			continue
		}
		hwnd := uintptr(e.Hwnd)
		if winIsWindow(hwnd) {
			pid := winThreadProcessID(hwnd)
			if roomProcessMatches(e, winProcessPath(pid), winAppUserModelID(hwnd)) && !winIsWindowVisible(hwnd) {
				winShowWindow(hwnd, roomShowStateCode(e))
			}
		}
		done = append(done, e.Hwnd)
	}
	ledger.forget(done, ledgerPath)
	var screens []wlRect
	for _, d := range roomConnectedDisplays() {
		screens = append(screens, d.Frame)
	}
	returned := 0
	for _, e := range entries {
		if e.Hidden {
			continue
		}
		if roomUnparkEntry(ledger, e, ledgerPath, screens) {
			returned++
		}
	}
	return returned
}

func roomWaitUntil(deadline time.Time, interval time.Duration, done func() bool) {
	for !done() && time.Now().Before(deadline) {
		time.Sleep(interval)
	}
}

// roomEnter walks into a room: its windows land on one display, everything
// else steps back.
// shortcut: entering waits synchronously (up to 10 s for a launched app) on
// the UI thread; move to a timer if a stub app that opens no window stalls it.
func roomEnter(roomIn room, ctx *roomEnterContext) roomOutcome {
	var outcome roomOutcome
	displays := roomConnectedDisplays()
	if len(displays) == 0 {
		return outcome
	}
	target := ctx.target
	foundTarget := false
	for _, d := range displays {
		if strings.EqualFold(d.Device, target.Device) {
			foundTarget = true
		}
	}
	if !foundTarget {
		target = displays[0]
	}
	minimums := map[string]roomSize{}
	if ctx.minimums != nil && ctx.minimums.sizes != nil {
		minimums = ctx.minimums.sizes
	}

	roomAppKeys := map[string]bool{}
	for _, w := range roomIn.Windows {
		roomAppKeys[roomAppKey(w.App, w.AppID, w.AppName)] = true
	}

	// 1. Unhide the room's apps that were hidden, then launch apps that are not running.
	var unhiddenKeysHwnd []uint64
	unhiddenAppKeys := map[string]bool{}
	if ctx.ledger != nil {
		entries := slices.Clone(ctx.ledger.Entries)
		for _, e := range entries {
			if !e.Hidden {
				continue
			}
			if !roomAppKeys[roomAppKey(e.App, e.AppID, e.AppName)] {
				continue
			}
			hwnd := uintptr(e.Hwnd)
			if winIsWindow(hwnd) {
				pid := winThreadProcessID(hwnd)
				if roomProcessMatches(e, winProcessPath(pid), winAppUserModelID(hwnd)) {
					if !winIsWindowVisible(hwnd) {
						winShowWindow(hwnd, roomShowStateCode(e))
					}
					unhiddenAppKeys[roomAppKey(e.App, e.AppID, e.AppName)] = true
				}
			}
			unhiddenKeysHwnd = append(unhiddenKeysHwnd, e.Hwnd)
		}
		if len(unhiddenKeysHwnd) > 0 {
			ctx.ledger.forget(unhiddenKeysHwnd, ctx.ledgerPath)
		}
	}

	live := roomSnapshotWindows()
	launched := map[string]bool{}
	for _, w := range roomIn.Windows {
		key := roomAppKey(w.App, w.AppID, w.AppName)
		if launched[key] {
			continue
		}
		running := false
		for _, l := range live {
			if roomSameAppWindow(w, l) {
				running = true
				break
			}
		}
		if running {
			continue
		}
		if roomLaunchWindow(w) {
			launched[key] = true
		}
	}
	if len(launched) > 0 || len(unhiddenAppKeys) > 0 {
		deadline := time.Now().Add(600 * time.Millisecond)
		interval := 20 * time.Millisecond
		if len(launched) > 0 {
			deadline = time.Now().Add(10000 * time.Millisecond)
			interval = 200 * time.Millisecond
		}
		roomWaitUntil(deadline, interval, func() bool {
			snapshot := roomSnapshotWindows()
			plan := roomMakePlan(roomIn, snapshot, target, ctx.gap, minimums, ctx.claimed)
			for _, index := range plan.Missing {
				if index < 0 || index >= len(roomIn.Windows) {
					continue
				}
				w := roomIn.Windows[index]
				key := roomAppKey(w.App, w.AppID, w.AppName)
				if launched[key] || unhiddenAppKeys[key] {
					return false
				}
			}
			return true
		})
	}

	// 2. Plan and place every window in one step.
	live = roomSnapshotWindows()
	plan := roomMakePlan(roomIn, live, target, ctx.gap, minimums, ctx.claimed)
	for _, index := range plan.Missing {
		if index < 0 || index >= len(roomIn.Windows) {
			continue
		}
		w := roomIn.Windows[index]
		name := w.AppName
		if name == "" {
			if w.App == "" {
				name = w.AppID
			} else {
				name = w.App
			}
		}
		if name != "" {
			outcome.missing = append(outcome.missing, name)
		}
	}
	if len(plan.Placements) == 0 {
		return outcome
	}

	for _, p := range plan.Placements {
		roomPlaceWindowInRoom(uintptr(p.Hwnd), p.Frame)
	}

	// Minimum sizes: ask a refusing window once more, learn what it keeps,
	// re-plan at most twice.
	for pass := 0; pass < 2; pass++ {
		time.Sleep(150 * time.Millisecond)
		type refusal struct {
			placement roomPlacement
			key       string
			wanted    roomSize
		}
		var refusing []refusal
		for _, p := range plan.Placements {
			hwnd := uintptr(p.Hwnd)
			if !winIsWindow(hwnd) {
				continue
			}
			actual := winVisibleBounds(hwnd)
			wanted := roomSize{wlWidth(p.Frame), wlHeight(p.Frame)}
			aw, ah := wlWidth(actual), wlHeight(actual)
			if aw > wanted.Width+4 || ah > wanted.Height+4 {
				w := roomIn.Windows[p.Index]
				refusing = append(refusing, refusal{p, roomAppKey(w.App, w.AppID, w.AppName), wanted})
			}
		}
		if len(refusing) == 0 {
			break
		}
		for _, r := range refusing {
			roomPlaceWindowInRoom(uintptr(r.placement.Hwnd), r.placement.Frame)
		}
		time.Sleep(150 * time.Millisecond)
		learned := false
		for _, r := range refusing {
			hwnd := uintptr(r.placement.Hwnd)
			if !winIsWindow(hwnd) {
				continue
			}
			actual := winVisibleBounds(hwnd)
			aw, ah := wlWidth(actual), wlHeight(actual)
			refused := roomSize{}
			if aw > r.wanted.Width+4 {
				refused.Width = aw
			}
			if ah > r.wanted.Height+4 {
				refused.Height = ah
			}
			if ctx.minimums != nil && ctx.minimums.learn(refused, r.key) {
				learned = true
			}
		}
		if ctx.minimums == nil || !learned {
			break
		}
		if ctx.minimumsPath != "" {
			ctx.minimums.save(ctx.minimumsPath)
		}
		minimums = ctx.minimums.sizes
		live = roomSnapshotWindows()
		replanned := roomMakePlan(roomIn, live, target, ctx.gap, minimums, ctx.claimed)
		if len(replanned.Placements) == 0 {
			break
		}
		plan = replanned
		for _, p := range plan.Placements {
			roomPlaceWindowInRoom(uintptr(p.Hwnd), p.Frame)
		}
	}

	// 3. Park the other windows of the room's apps, writing each way back
	// before it moves.
	live = roomSnapshotWindows()
	plan = roomMakePlan(roomIn, live, target, ctx.gap, minimums, ctx.claimed)
	for _, hwndValue := range plan.Parks {
		var window *roomLiveWindow
		for i := range live {
			if live[i].Hwnd == hwndValue {
				window = &live[i]
			}
		}
		hwnd := uintptr(hwndValue)
		if window == nil || !winIsWindow(hwnd) || ctx.ledger == nil {
			continue
		}
		host := roomDisplayForRect(window.Frame, displays)
		hostDisplay := displays[0]
		if host >= 0 && host < len(displays) {
			hostDisplay = displays[host]
		}
		var avoiding []wlRect
		for _, d := range displays {
			if d.Device != hostDisplay.Device {
				avoiding = append(avoiding, d.Frame)
			}
		}
		entry := roomLedgerEntry{
			Hwnd:    hwndValue,
			Hidden:  false,
			State:   0,
			App:     window.App,
			AppID:   window.AppID,
			AppName: window.AppName,
			Title:   window.Title,
			Frame:   window.Frame,
		}
		if window.Maximized {
			entry.State = 1
		}
		if entry.App != "" || entry.AppID != "" {
			if !ctx.ledger.record(entry, ctx.ledgerPath) {
				continue // no way back on disk: do not move
			}
			if winIsZoomed(hwnd) {
				winShowWindow(hwnd, wlSWRestore)
			}
			size := roomSize{wlWidth(window.Frame), wlHeight(window.Frame)}
			origin := roomParkingOrigin(size, hostDisplay.Work, avoiding)
			parked := wlRect{origin.X, origin.Y, origin.X + size.Width, origin.Y + size.Height}
			if roomSetVisibleFrame(hwnd, parked) {
				outcome.parked++
			} else {
				ctx.ledger.forget([]uint64{hwndValue}, ctx.ledgerPath)
			}
		}
	}

	// 4. Return any parked window whose app this room is about to hide.
	if ctx.ledger != nil {
		var frames []wlRect
		for _, d := range displays {
			frames = append(frames, d.Frame)
		}
		staying := map[uint64]bool{}
		for _, p := range plan.Placements {
			staying[p.Hwnd] = true
		}
		for _, hwndValue := range plan.Parks {
			staying[hwndValue] = true
		}
		parked := slices.Clone(ctx.ledger.Entries)
		for _, e := range parked {
			if !e.Hidden && !staying[e.Hwnd] {
				roomUnparkEntry(ctx.ledger, e, ctx.ledgerPath, frames)
			}
		}
	}

	// 5. Raise back to front, so the main window ends frontmost and focused.
	for i := len(plan.Placements) - 1; i >= 1; i-- {
		hwnd := uintptr(plan.Placements[i].Hwnd)
		if winIsWindow(hwnd) {
			winSetWindowPos(hwnd, 0, 0, 0, 0, 0, wlSWPNoMove|wlSWPNoSize|wlSWPNoActivate)
		}
	}
	mainWindow := uintptr(plan.Placements[0].Hwnd)
	if winIsWindow(mainWindow) {
		winSetWindowPos(mainWindow, 0, 0, 0, 0, 0, wlSWPNoMove|wlSWPNoSize|wlSWPNoActivate)
		winSetForegroundWindow(mainWindow)
	}

	// 6. Hide windows of every other app, writing them to the ledger first so
	// a crash cannot strand them.
	afterPlace := roomSnapshotWindows()
	for _, w := range afterPlace {
		if plan.Keeps[roomAppKey(w.App, w.AppID, w.AppName)] {
			continue
		}
		hwnd := uintptr(w.Hwnd)
		if !winIsWindow(hwnd) || !winIsWindowVisible(hwnd) {
			continue
		}
		if ctx.ledger == nil {
			continue
		}
		entry := roomLedgerEntry{
			Hwnd:    w.Hwnd,
			Hidden:  true,
			State:   0,
			App:     w.App,
			AppID:   w.AppID,
			AppName: w.AppName,
			Title:   w.Title,
			Frame:   w.Frame,
		}
		if w.Minimized {
			entry.State = 2
		} else if w.Maximized {
			entry.State = 1
		}
		if entry.App == "" && entry.AppID == "" {
			continue
		}
		if !ctx.ledger.record(entry, ctx.ledgerPath) {
			continue
		}
		winShowWindow(hwnd, wlSWHide)
		if winIsWindowVisible(hwnd) {
			ctx.ledger.forget([]uint64{w.Hwnd}, ctx.ledgerPath)
		}
	}

	// 7. One correction for a window that applied its frame late or bounced,
	// then settle the ledger.
	time.Sleep(250 * time.Millisecond)
	for _, p := range plan.Placements {
		hwnd := uintptr(p.Hwnd)
		if !winIsWindow(hwnd) {
			continue
		}
		placedWindow := roomIn.Windows[p.Index]
		minimum := roomSize{}
		if ctx.minimums != nil {
			minimum = ctx.minimums.sizeFor(roomAppKey(placedWindow.App, placedWindow.AppID, placedWindow.AppName))
		}
		if !roomLandsOn(winVisibleBounds(hwnd), p.Frame, minimum) {
			roomPlaceWindowInRoom(hwnd, p.Frame)
		}
	}
	if ctx.ledger != nil {
		for _, p := range plan.Placements {
			if ctx.ledger.find(p.Hwnd, false) == nil {
				continue
			}
			hwnd := uintptr(p.Hwnd)
			if !winIsWindow(hwnd) {
				continue
			}
			actual := winVisibleBounds(hwnd)
			shared := wlIntersect(actual, p.Frame)
			area := int64(wlWidth(p.Frame)) * int64(wlHeight(p.Frame))
			sharedArea := int64(wlWidth(shared)) * int64(wlHeight(shared))
			if area > 0 && sharedArea >= area/2 {
				ctx.ledger.forget([]uint64{p.Hwnd}, ctx.ledgerPath)
			}
		}
	}
	outcome.placed = len(plan.Placements)
	return outcome
}
