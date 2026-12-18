//go:build !windows

package main

// pasteIntoPreviousApp is unavailable outside Windows; callers keep the
// content on the clipboard.
func pasteIntoPreviousApp(*launcher) bool { return false }
