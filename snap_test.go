package main

import (
	"image/png"
	"os"
	"testing"
	"time"

	"github.com/egoist/mygo/ui"
)

// TestRenderSnap renders the palette offscreen when SNAP_PATH is set, for
// visual checks without opening a window (the real app icons need the app
// runtime, so tests use the placeholder avatars). SNAP_QUERY sets the query;
// SNAP_ACTIONS=1 opens the Ctrl+K action menu for the chosen row.
func TestRenderSnap(t *testing.T) {
	out := os.Getenv("SNAP_PATH")
	if out == "" {
		t.Skip("SNAP_PATH not set")
	}
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	if q := os.Getenv("SNAP_QUERY"); q != "" {
		l.query.Set(q)
	}
	var img = ui.Render(l.view, width, height, 2)
	if os.Getenv("SNAP_ACTIONS") != "" {
		tt := ui.NewTester(l.view, width, height)
		tt.Frame()
		if q := os.Getenv("SNAP_QUERY"); q != "" {
			l.query.Set(q)
			tt.Frame()
		}
		tt.Key(ui.Ctrl, ui.KeyK)
		tt.Frame()
		tt.Advance(300 * time.Millisecond)
		img = tt.Image()
	}
	f, err := os.Create(out)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	if err := png.Encode(f, img); err != nil {
		t.Fatal(err)
	}
}
