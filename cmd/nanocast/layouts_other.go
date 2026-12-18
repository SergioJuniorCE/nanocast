//go:build !windows

package main

func layConnectedDisplays() []layDisplay                                { return nil }
func laySnapshotWindows() []layWindow                                   { return nil }
func layCaptureLayout(name string) layLayout                            { return layLayout{Name: name} }
func layLaunchEntry(entry layEntry) bool                                { return false }
func layPlaceWindow(hwnd uintptr, visibleTarget wlRect, state layState) {}
func layoutsRunRestore(layout layLayout)                                {}
