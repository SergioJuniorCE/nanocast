package main

import (
	"image/png"
	"os"
	"testing"

	"github.com/egoist/mygo/ui"
)

// TestRenderSnap renders the palette offscreen when SNAP_PATH is set, for
// visual checks without opening a window (the real app icons need the app
// runtime, so tests use the placeholder avatars).
func TestRenderSnap(t *testing.T) {
	out := os.Getenv("SNAP_PATH")
	if out == "" {
		t.Skip("SNAP_PATH not set")
	}
	l := testLauncher(t)
	l.apps.Set(installed())
	if q := os.Getenv("SNAP_QUERY"); q != "" {
		l.query.Set(q)
	}
	img := ui.Render(l.view, width, height, 2)
	f, err := os.Create(out)
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	if err := png.Encode(f, img); err != nil {
		t.Fatal(err)
	}
}
