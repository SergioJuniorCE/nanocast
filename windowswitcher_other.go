//go:build !windows

package main

type windowSwitcherInfo struct {
	hwnd  uintptr
	title string
	app   string
}

func windowSwitcherSnapshot() []windowSwitcherInfo { return nil }
func windowFocusHandle(hwnd uintptr)               {}
