//go:build !windows

package main

import "testing"

func TestPasteIntoStubCopiesAndHides(t *testing.T) {
	l := testLauncher(t)
	var copied string
	hidden := 0
	l.copyText = func(s string) { copied = s }
	l.hide = func() { hidden++ }
	text := "hello"
	if pasteInto(pasteRequest{l: l, text: &text, hide: func() {
		if l.hide != nil {
			l.hide()
		}
	}}) {
		t.Fatal("pasteInto stub returned true")
	}
	if copied != "hello" || hidden != 1 {
		t.Fatalf("copied=%q hidden=%d", copied, hidden)
	}
	if pasteIntoPreviousApp(l) {
		t.Fatal("pasteIntoPreviousApp stub returned true")
	}
}
