//go:build !windows

package main

func invokeUIAItemPlatform(hwnd uintptr, parents []string, title string) bool { return false }
