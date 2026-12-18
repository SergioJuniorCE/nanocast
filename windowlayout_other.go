//go:build !windows

package main

func windowFocusPrevious(l *launcher)                        {}
func windowCloseHandle(l *launcher, hwnd uintptr)            {}
func windowMinimizeHandle(l *launcher, hwnd uintptr)         {}
func wlPerformImpl(l *launcher, c wlCommand, target *wlRect) {}
func windowPerformPreset(l *launcher, preset wsPreset)       {}
