package main

import (
	"slices"
	"testing"
)

func TestPasteKeySequence(t *testing.T) {
	got := pasteKeySequence(1, 1)
	want := []pasteKey{
		{vkBack, 0},
		{vkBack, pasteKeyUp},
		{vkControl, 0},
		{vkV, 0},
		{vkV, pasteKeyUp},
		{vkControl, pasteKeyUp},
		{vkLeft, pasteKeyExtended},
		{vkLeft, pasteKeyExtended | pasteKeyUp},
	}
	if !slices.Equal(got, want) {
		t.Fatalf("pasteKeySequence = %+v, want %+v", got, want)
	}
	if got := pasteKeySequence(-1, -1); !slices.Equal(got, ctrlKeySequence(vkV)) {
		t.Fatalf("negative counts = %+v", got)
	}
}

func TestClipboardBorrowRestore(t *testing.T) {
	var b clipboardBorrow
	if _, ok := b.arm(1); ok {
		t.Fatal("armed a borrow with nothing saved")
	}

	// Restore when the clipboard sequence still matches.
	b.remember("original", true)
	gen, ok := b.arm(10)
	if !ok {
		t.Fatal("arm with saved text failed")
	}
	if text, ok := b.expire(gen, 10); !ok || text != "original" {
		t.Fatalf("expire = %q, %v; want original", text, ok)
	}
	if _, ok := b.expire(gen, 10); ok {
		t.Fatal("expired twice")
	}

	// A newer clipboard write cancels the restore and clears the loan.
	b.remember("original", true)
	gen, _ = b.arm(20)
	if _, ok := b.expire(gen, 21); ok {
		t.Fatal("restored over a newer clipboard write")
	}
	if _, ok := b.expire(gen, 20); ok {
		t.Fatal("expired after sequence mismatch")
	}

	// Overlapping paste carries the original text forward; a stale timer for
	// the first paste must not clear the second loan.
	b.remember("original", true)
	gen1, _ := b.arm(30)
	if text, ok := b.settle(30); !ok || text != "original" {
		t.Fatalf("settle = %q, %v; want original", text, ok)
	}
	b.remember("original", true)
	gen2, ok := b.arm(40)
	if !ok {
		t.Fatal("second arm failed")
	}
	if _, ok := b.expire(gen1, 40); ok {
		t.Fatal("stale timer restored")
	}
	if text, ok := b.expire(gen2, 40); !ok || text != "original" {
		t.Fatalf("second expire = %q, %v; want original", text, ok)
	}

	// Empty plain text is still a valid clipboard to restore.
	b.remember("", true)
	gen, ok = b.arm(50)
	if !ok {
		t.Fatal("empty text was not restorable")
	}
	if text, ok := b.expire(gen, 50); !ok || text != "" {
		t.Fatalf("empty expire = %q, %v", text, ok)
	}

	// No plain-text clipboard means no timer and no restore.
	b.remember("", false)
	if _, ok := b.arm(60); ok {
		t.Fatal("armed without previous plain text")
	}
}

func TestPasteTextIntoPreviousNilLauncher(t *testing.T) {
	if pasteTextIntoPrevious(nil, "text", true, 0, 0) {
		t.Fatal("paste with nil launcher returned true")
	}
}
