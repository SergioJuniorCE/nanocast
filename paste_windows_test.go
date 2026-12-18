//go:build windows

package main

import (
	"reflect"
	"testing"
	"time"
	"unsafe"
)

func TestPasteIntoPreviousApp(t *testing.T) {
	if unsafe.Sizeof(uintptr(0)) == 8 && unsafe.Sizeof(winInput{}) != 40 {
		t.Fatalf("winInput size = %d, want 40", unsafe.Sizeof(winInput{}))
	}
	l := testLauncher(t)
	oldGet, oldSet, oldIs, oldRoot := winGetForegroundWindow, winSetForegroundWindow, winIsWindow, winRootOwner
	oldSend, oldWait := winSendInputs, winWaitForFocus
	oldPrev := l.previousWindow()
	t.Cleanup(func() {
		winGetForegroundWindow, winSetForegroundWindow, winIsWindow, winRootOwner = oldGet, oldSet, oldIs, oldRoot
		winSendInputs, winWaitForFocus = oldSend, oldWait
		l.previousHWND.Store(oldPrev)
	})

	fg := uintptr(100)
	var events []string
	var sent []winInput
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
	winWaitForFocus = func(target uintptr) bool {
		events = append(events, "wait")
		f := winGetForegroundWindow()
		return f != 0 && (f == target || winRootOwner(f) == winRootOwner(target))
	}
	winSendInputs = func(inputs []winInput) bool {
		events = append(events, "send")
		sent = append([]winInput(nil), inputs...)
		return true
	}

	l.hide = func() { events = append(events, "hide") }

	// The palette took focus from window 100; remember 100 and ignore self.
	l.rememberPreviousCandidate(100, 1, 0, 0)
	if got := l.previousWindow(); got != 100 {
		t.Fatalf("remembered = %d, want 100", got)
	}
	l.rememberPreviousCandidate(100, 100, 0, 0)
	if got := l.previousWindow(); got != 100 {
		t.Fatalf("remember self overwrote previous: %d", got)
	}
	fg = 1 // palette owns foreground

	if !pasteIntoPreviousApp(l) {
		t.Fatal("pasteIntoPreviousApp returned false")
	}
	if want := []string{"set", "wait", "hide", "send"}; !reflect.DeepEqual(events, want) {
		t.Fatalf("events = %v, want %v", events, want)
	}
	if want := pasteKeyInputs(0, 0); len(sent) != 4 || !reflect.DeepEqual(sent, want) {
		t.Fatalf("sent inputs = %+v, want %+v", sent, want)
	}

	// SetForegroundWindow returns true, but the foreground drifts to
	// another root: still hides, never pastes.
	events = nil
	fg = 1
	rootMismatch = true
	if pasteIntoPreviousApp(l) {
		t.Error("pasteIntoPreviousApp returned true despite root mismatch")
	}
	if want := []string{"set", "wait", "hide"}; !reflect.DeepEqual(events, want) {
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
	if want := []string{"set", "wait", "hide"}; !reflect.DeepEqual(events, want) {
		t.Fatalf("set failed events = %v, want %v", events, want)
	}

	// Unknown target: hides without trying to focus or paste.
	events = nil
	setOK = true
	l.previousHWND.Store(999)
	if pasteIntoPreviousApp(l) {
		t.Error("pasteIntoPreviousApp returned true for invalid target")
	}
	if want := []string{"hide"}; !reflect.DeepEqual(events, want) {
		t.Fatalf("invalid target events = %v, want %v", events, want)
	}
}

func TestPasteKeyInputs(t *testing.T) {
	got := pasteKeyInputs(1, 1)
	want := []winInput{
		{Type: 1, Ki: winKeybdInput{Vk: vkBack}},
		{Type: 1, Ki: winKeybdInput{Vk: vkBack, Flags: pasteKeyUp}},
		{Type: 1, Ki: winKeybdInput{Vk: uint16(vkControl)}},
		{Type: 1, Ki: winKeybdInput{Vk: vkV}},
		{Type: 1, Ki: winKeybdInput{Vk: vkV, Flags: pasteKeyUp}},
		{Type: 1, Ki: winKeybdInput{Vk: uint16(vkControl), Flags: pasteKeyUp}},
		{Type: 1, Ki: winKeybdInput{Vk: vkLeft, Flags: pasteKeyExtended}},
		{Type: 1, Ki: winKeybdInput{Vk: vkLeft, Flags: pasteKeyExtended | pasteKeyUp}},
	}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("pasteKeyInputs = %+v, want %+v", got, want)
	}
}

func TestCopyTextForPasteRestoresClipboard(t *testing.T) {
	oldSeq, oldHas, oldRead, oldWrite := winClipboardSequence, winClipboardHasText, winClipboardReadText, winClipboardWriteText
	oldAfter := winClipboardAfterFunc
	t.Cleanup(func() {
		winClipboardSequence, winClipboardHasText, winClipboardReadText, winClipboardWriteText = oldSeq, oldHas, oldRead, oldWrite
		winClipboardAfterFunc = oldAfter
		pasteClipboardBorrow = clipboardBorrow{}
	})
	pasteClipboardBorrow = clipboardBorrow{}

	clipboard := "original"
	seq := uint32(1)
	var fire func()
	winClipboardSequence = func() uint32 { return seq }
	winClipboardHasText = func() bool { return clipboard != "" }
	winClipboardReadText = func() string { return clipboard }
	winClipboardWriteText = func(_ *launcher, text string) { clipboard = text; seq++ }
	winClipboardAfterFunc = func(d time.Duration, f func()) *time.Timer {
		if d != clipboardRestoreDelay {
			t.Errorf("restore delay = %v, want %v", d, clipboardRestoreDelay)
		}
		fire = f
		return nil
	}
	l := testLauncher(t)

	copyTextForPaste(l, "pasted", true)
	if clipboard != "pasted" || fire == nil {
		t.Fatalf("after copy clipboard=%q fire=%v", clipboard, fire != nil)
	}
	fire()
	if clipboard != "original" {
		t.Fatalf("restored clipboard = %q, want original", clipboard)
	}

	// A newer clipboard write wins over the pending restore.
	fire = nil
	copyTextForPaste(l, "pasted again", true)
	if fire == nil {
		t.Fatal("no restore timer scheduled")
	}
	seq++
	clipboard = "user copied"
	fire()
	if clipboard != "user copied" {
		t.Fatalf("newer clipboard overwritten with %q", clipboard)
	}
}
