//go:build windows

package main

import (
	"reflect"
	"testing"
	"unsafe"
)

func TestPasteIntoPreviousApp(t *testing.T) {
	if unsafe.Sizeof(uintptr(0)) == 8 && unsafe.Sizeof(winInput{}) != 40 {
		t.Fatalf("winInput size = %d, want 40", unsafe.Sizeof(winInput{}))
	}
	oldGet, oldSet, oldIs, oldRoot, oldSend := winGetForegroundWindow, winSetForegroundWindow, winIsWindow, winRootOwner, winSendCtrlV
	oldPrev := previousForegroundWindow()
	t.Cleanup(func() {
		winGetForegroundWindow, winSetForegroundWindow, winIsWindow, winRootOwner, winSendCtrlV = oldGet, oldSet, oldIs, oldRoot, oldSend
		previousForeground.mu.Lock()
		previousForeground.hwnd = oldPrev
		previousForeground.mu.Unlock()
	})

	fg := uintptr(100)
	var events []string
	setOK := true
	rootMismatch := false
	winGetForegroundWindow = func() uintptr { return fg }
	winIsWindow = func(h uintptr) bool { return h == 100 || h == 200 }
	winSetForegroundWindow = func(h uintptr) bool {
		events = append(events, "set")
		if !setOK {
			return false
		}
		fg = h
		if rootMismatch {
			fg = 200
		}
		return true
	}
	winRootOwner = func(h uintptr) uintptr {
		if h == 100 {
			return 1
		}
		return 2
	}
	winSendCtrlV = func() { events = append(events, "send") }

	l := testLauncher(t)
	l.hide = func() { events = append(events, "hide") }

	// The palette took focus from window 100; remember 100 and ignore self.
	rememberPreviousForeground(1) // fg is 100 != 1
	if got := previousForegroundWindow(); got != 100 {
		t.Fatalf("remembered = %d, want 100", got)
	}
	rememberPreviousForeground(100)
	if got := previousForegroundWindow(); got != 100 {
		t.Fatalf("remember self overwrote previous: %d", got)
	}
	fg = 1 // palette owns foreground

	if !pasteIntoPreviousApp(l) {
		t.Fatal("pasteIntoPreviousApp returned false")
	}
	if want := []string{"set", "hide", "send"}; !reflect.DeepEqual(events, want) {
		t.Fatalf("events = %v, want %v", events, want)
	}

	// SetForegroundWindow only returns true, but the foreground drifts to
	// another root: still hides, never pastes.
	events = nil
	fg = 1
	rootMismatch = true
	if pasteIntoPreviousApp(l) {
		t.Error("pasteIntoPreviousApp returned true despite root mismatch")
	}
	if want := []string{"set", "hide"}; !reflect.DeepEqual(events, want) {
		t.Fatalf("root mismatch events = %v, want %v", events, want)
	}

	// SetForegroundWindow fails: hides, no paste.
	events = nil
	fg = 1
	rootMismatch = false
	setOK = false
	if pasteIntoPreviousApp(l) {
		t.Error("pasteIntoPreviousApp returned true despite SetForegroundWindow failure")
	}
	if want := []string{"set", "hide"}; !reflect.DeepEqual(events, want) {
		t.Fatalf("set failed events = %v, want %v", events, want)
	}

	// Unknown target: hides without trying to focus or paste.
	events = nil
	setOK = true
	previousForeground.mu.Lock()
	previousForeground.hwnd = 999
	previousForeground.mu.Unlock()
	if pasteIntoPreviousApp(l) {
		t.Error("pasteIntoPreviousApp returned true for invalid target")
	}
	if want := []string{"hide"}; !reflect.DeepEqual(events, want) {
		t.Fatalf("invalid target events = %v, want %v", events, want)
	}
}
