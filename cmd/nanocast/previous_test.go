package main

import "testing"

func TestPreviousWindowCandidate(t *testing.T) {
	cases := []struct {
		name           string
		fg, self       uintptr
		fgPID, selfPID uint32
		want           bool
	}{
		{"none", 0, 0, 0, 100, false},
		{"panel", 42, 42, 7, 100, false},
		{"own process", 42, 0, 100, 100, false},
		{"other process", 42, 7, 200, 100, true},
		{"unknown pid other window", 42, 7, 0, 100, true},
	}
	for _, c := range cases {
		if got := previousWindowCandidate(c.fg, c.self, c.fgPID, c.selfPID); got != c.want {
			t.Errorf("%s: candidate = %v, want %v", c.name, got, c.want)
		}
	}
}

func TestLauncherPreviousWindow(t *testing.T) {
	var nilLauncher *launcher
	if got := nilLauncher.previousWindow(); got != 0 {
		t.Fatalf("nil launcher previousWindow = %d", got)
	}
	l := testLauncher(t)
	l.rememberPreviousCandidate(100, 1, 200, 100)
	if got := l.previousWindow(); got != 100 {
		t.Fatalf("remembered = %d, want 100", got)
	}
	// Own panel, own process and zero never overwrite the remembered app.
	for _, c := range []struct {
		fg, self       uintptr
		fgPID, selfPID uint32
	}{
		{100, 100, 200, 100},
		{300, 0, 100, 100},
		{0, 0, 0, 100},
	} {
		l.rememberPreviousCandidate(c.fg, c.self, c.fgPID, c.selfPID)
		if got := l.previousWindow(); got != 100 {
			t.Errorf("remember %+v overwrote previous with %d", c, got)
		}
	}
	l.rememberPreviousCandidate(400, 1, 300, 100)
	if got := l.previousWindow(); got != 400 {
		t.Fatalf("new previous = %d, want 400", got)
	}
}

func TestMenuTargetWindowDefaultsToLauncherPrevious(t *testing.T) {
	l := testLauncher(t)
	l.previousHWND.Store(77)
	if got := menuTargetWindow(l); got != 77 {
		t.Fatalf("menuTargetWindow = %d, want 77", got)
	}
}
