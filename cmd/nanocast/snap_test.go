package main

import (
	"image"
	"image/png"
	"os"
	"path/filepath"
	"testing"
	"time"

	"github.com/egoist/mygo/ui"
)

// TestRenderSnap renders the palette offscreen for
// visual checks without opening a window (the real app icons need the app
// runtime, so tests use the placeholder avatars). SNAP_QUERY sets the query;
// SNAP_ACTIONS=1 opens the Ctrl+K action menu for the chosen row.
func TestRenderSnap(t *testing.T) {
	out := os.Getenv("SNAP_PATH")
	if out == "" {
		out = filepath.Join(screenshotDir, "palette.png")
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
	saveScreenshot(t, out, img)
}

const screenshotDir = "../../build/screenshots"

func saveScreenshot(t *testing.T, out string, img image.Image) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(out), 0o755); err != nil {
		t.Fatal(err)
	}
	f, err := os.Create(out)
	if err != nil {
		t.Fatal(err)
	}

	if err := png.Encode(f, img); err != nil {
		f.Close()
		t.Fatal(err)
	}
	if err := f.Close(); err != nil {
		t.Fatal(err)
	}
}
