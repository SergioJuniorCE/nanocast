//go:build !windows

package main

func invokeUIAItemPlatform(hwnd uintptr, parents []string, title string) bool { return false }

func walkUiaMenu(hwnd uintptr) ([]menuItem, bool) { return nil, false }

func invokeUiaMenu(hwnd uintptr, parents []string, title string) bool { return false }
