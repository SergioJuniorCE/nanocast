//go:build !windows

package main

func (l *launcher) capturePreviousWindow()      {}
func windowFocusPrevious()                      {}
func windowTargetHandle() uintptr               { return 0 }
func windowCloseHandle(hwnd uintptr)            {}
func windowMinimizeHandle(hwnd uintptr)         {}
func wlPerformImpl(c wlCommand, target *wlRect) {}
func windowPerformPreset(preset wsPreset)       {}
