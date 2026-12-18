//go:build !windows

package main

func menuIsWindowPlatform(hwnd uintptr) bool { return false }

func walkWin32Menu(hwnd uintptr) ([]menuItem, bool) { return nil, false }

func invokeWin32Menu(hwnd uintptr, item menuItem) bool { return false }

func menuWindowPIDPlatform(hwnd uintptr) uint32 { return 0 }

func menuProcessNamePlatform(pid uint32) string { return "" }

func activateMenuTargetPlatform(hwnd uintptr) {}

func invokeWin32Platform(hwnd uintptr, item menuItem) bool { return false }

func walkMenuTargetPlatform(hwnd uintptr) ([]menuItem, bool) { return nil, false }

// The Windows menu walkers have no equivalent off Windows; report no menu.
func walkWin32Menu(hwnd uintptr) ([]menuItem, bool) { return nil, false }

func invokeWin32Menu(hwnd uintptr, item menuItem) bool { return false }
