//go:build windows

package main

import (
	"strings"
	"sync/atomic"
	"time"
)

const (
	layLaunchPollMs     = 200
	layLaunchDeadlineMs = 10000
)

type layWindow struct {
	hwnd  uintptr
	live  layLiveWindow
	frame wlRect // normal frame in virtual-screen coordinates
	state layState
}

func layConnectedDisplays() []layDisplay {
	displays := winDisplays()
	out := make([]layDisplay, 0, len(displays))
	for _, d := range displays {
		out = append(out, layDisplay{Device: d.device, Work: d.work})
	}
	return out
}

func laySnapshotWindows() []layWindow {
	var out []layWindow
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
		window := layWindow{hwnd: hwnd}
		window.live.Handle = len(out)
		window.live.App = winProcessPath(pid)
		window.live.AppID = winAppUserModelID(hwnd)
		window.live.Title = title
		iconic, zoomed := winIsIconic(hwnd), winIsZoomed(hwnd)
		switch {
		case iconic:
			window.state = layMinimized
		case zoomed:
			window.state = layMaximized
		default:
			window.state = layNormal
		}
		window.frame = winVisibleBounds(hwnd)
		if iconic || zoomed {
			if wp, ok := winGetWindowPlacement(hwnd); ok {
				normal := wp.RcNormalPosition.toWl()
				if wlWidth(normal) > 0 && wlHeight(normal) > 0 {
					window.frame = normal
				}
			}
		}
		out = append(out, window)
		return true
	})
	return out
}

func layCaptureLayout(name string) layLayout {
	layout := layLayout{Name: name}
	displays := layConnectedDisplays()
	if len(displays) == 0 {
		return layout
	}
	for _, window := range laySnapshotWindows() {
		if len(layout.Entries) >= layMaxEntries {
			break
		}
		if window.live.App == "" && window.live.AppID == "" {
			continue
		}
		d := layDisplayForRect(window.frame, displays)
		if d < 0 {
			continue
		}
		entry := layEntry{
			App:     layOneLine(window.live.App),
			AppID:   layOneLine(window.live.AppID),
			Title:   layOneLine(window.live.Title),
			Display: displays[d].Device,
			Work:    displays[d].Work,
			State:   window.state,
		}
		entry.setRect(layNormalize(window.frame, displays[d].Work))
		layout.Entries = append(layout.Entries, entry)
	}
	return layout
}

func layLaunchEntry(entry layEntry) bool {
	target := layLaunchTarget(entry)
	if target == "" {
		return false
	}
	if winShellExecuteOpen(target) {
		return true
	}
	if target != entry.AppID && entry.AppID != "" {
		if winShellExecuteOpen("shell:AppsFolder\\" + entry.AppID) {
			return true
		}
	}
	return false
}

// layPlaceWindow moves a window to visibleTarget using windowlayout's
// invisible-border compensation, then restores its maximized or minimized
// state.
func layPlaceWindow(hwnd uintptr, visibleTarget wlRect, state layState) {
	if !winIsWindow(hwnd) {
		return
	}
	if winIsIconic(hwnd) || winIsZoomed(hwnd) {
		winShowWindow(hwnd, wlSWRestore)
	}
	windowRect, ok := winGetWindowRect(hwnd)
	if !ok {
		return
	}
	ext, extOK := winDwmBounds(hwnd)
	if !extOK {
		ext = windowRect
	}
	target := wlWindowRectFor(visibleTarget, windowRect, ext)
	winSetWindowPos(hwnd, 0, target.Left, target.Top, wlWidth(target), wlHeight(target),
		wlSWPNoZOrder|wlSWPNoActivate)
	if state == layMaximized {
		winShowWindow(hwnd, wlSWShowMaximized)
	} else if state == layMinimized {
		winShowWindow(hwnd, wlSWMinimize)
	}
}

var layRestoreGen atomic.Uint64

type layPendingWindow struct {
	entry  layEntry
	target wlRect
	state  layState
}

// layoutsRunRestore places matched windows now and polls briefly for launched
// apps to open their windows.
func layoutsRunRestore(layout layLayout) {
	gen := layRestoreGen.Add(1)
	displays := layConnectedDisplays()
	if len(displays) == 0 {
		return
	}
	windows := laySnapshotWindows()
	live := make([]layLiveWindow, len(windows))
	for i := range windows {
		live[i] = windows[i].live
	}
	var pending []layPendingWindow
	var bound []uintptr
	for _, item := range layPlan(layout, displays, live) {
		if item.Entry < 0 || item.Entry >= len(layout.Entries) {
			continue
		}
		entry := layout.Entries[item.Entry]
		if item.Live >= 0 && item.Live < len(windows) && winIsWindow(windows[item.Live].hwnd) {
			hwnd := windows[item.Live].hwnd
			layPlaceWindow(hwnd, item.Target, item.State)
			bound = append(bound, hwnd)
			continue
		}
		already := false
		for _, p := range pending {
			if laySameApp(p.entry, entry) {
				already = true
				break
			}
		}
		if already || !layLaunchEntry(entry) {
			continue
		}
		pending = append(pending, layPendingWindow{entry, item.Target, item.State})
	}
	if len(pending) == 0 {
		return
	}
	go func() {
		deadline := time.Now().Add(layLaunchDeadlineMs * time.Millisecond)
		for len(pending) > 0 && time.Now().Before(deadline) {
			time.Sleep(layLaunchPollMs * time.Millisecond)
			if layRestoreGen.Load() != gen {
				return
			}
			windows := laySnapshotWindows()
			live := make([]layLiveWindow, len(windows))
			for i := range windows {
				live[i] = windows[i].live
			}
			used := make([]bool, len(windows))
			for i := range windows {
				for _, hwnd := range bound {
					if hwnd == windows[i].hwnd {
						used[i] = true
					}
				}
			}
			for p := 0; p < len(pending); {
				found := layFindWindow(pending[p].entry, live, used)
				if found < 0 {
					p++
					continue
				}
				hwnd := windows[found].hwnd
				layPlaceWindow(hwnd, pending[p].target, pending[p].state)
				bound = append(bound, hwnd)
				used[found] = true
				pending = append(pending[:p], pending[p+1:]...)
			}
		}
	}()
}
