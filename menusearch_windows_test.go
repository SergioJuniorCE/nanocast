//go:build windows

package main

import "testing"

func TestMenuSearchPlatformRejectsInvalidWindows(t *testing.T) {
	if items, hasBar := walkWin32Menu(0); len(items) != 0 || hasBar {
		t.Error("walkWin32Menu(0) should report no menu")
	}
	if invokeWin32Menu(0, makeMenuItem("Close", []string{"System"}, "")) {
		t.Error("invokeWin32Menu(0) should fail")
	}
	if items, hasBar := walkUiaMenu(0); len(items) != 0 || hasBar {
		t.Error("walkUiaMenu(0) should report no menu")
	}
	if invokeUiaMenu(0, nil, "Close") {
		t.Error("invokeUiaMenu(0) should fail")
	}
}
