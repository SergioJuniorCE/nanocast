//go:build !windows

package main

func (l *launcher) captureMenuTarget() {}

func menuTargetWindowPlatform() uintptr { return 0 }

func menuIsWindowPlatform(hwnd uintptr) bool { return false }

func menuWindowPIDPlatform(hwnd uintptr) uint32 { return 0 }

func menuProcessNamePlatform(pid uint32) string { return "" }

func activateMenuTargetPlatform(hwnd uintptr) {}

func invokeWin32Platform(hwnd uintptr, item menuItem) bool { return false }

func walkMenuTargetPlatform(hwnd uintptr) ([]menuItem, bool) { return nil, false }
