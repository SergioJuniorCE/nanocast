//go:build windows

package main

import (
	"image"
	"os"
	"path/filepath"
	"testing"

	"github.com/egoist/mygo/ui"
)

func TestCameraCommandFollowsSettings(t *testing.T) {
	dir := t.TempDir()
	l := newLauncherWith(dir)
	if l.commandByID("nanocast:camera") != nil {
		t.Fatal("camera command shown by default")
	}
	settingsPath := filepath.Join(dir, "settings.ini")
	if err := os.WriteFile(settingsPath, []byte("[Camera]\nenabled=1\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l = newLauncherWith(dir)
	cmd := l.commandByID("nanocast:camera")
	if cmd == nil || cmd.title != "Camera" {
		t.Fatalf("camera command missing when enabled: %+v", cmd)
	}
	if err := os.WriteFile(settingsPath, []byte("[Camera]\nenabled=0\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l = newLauncherWith(dir)
	if l.commandByID("nanocast:camera") != nil {
		t.Error("camera command shown when disabled")
	}
}

func TestCameraViewStates(t *testing.T) {
	c := &cameraSession{status: cameraStatusNoCamera, mirrored: true}
	c.tick = ui.NewSignal(0)
	c.bitmap = ui.NewBitmap(image.NewRGBA(image.Rect(0, 0, 1, 1)))
	tt := ui.NewTester(func() { c.view() }, 560, 420)
	tt.Frame()
	if !tt.HasText("No camera found.") || !tt.HasText("Close") {
		t.Fatalf("error state texts = %v", tt.Texts())
	}
	if tt.HasText("Take Photo") {
		t.Error("Take Photo shown before camera is live")
	}

	c.status = cameraStatusOk
	c.reader = 1
	c.display = cameraFrame{width: 2, height: 2, bgra: make([]byte, 16)}
	c.tick.Update(func(v int) int { return v + 1 })
	tt.Frame()
	for _, want := range []string{"Mirror", "Take Photo", "Close"} {
		if !tt.HasText(want) {
			t.Errorf("live state missing %q, texts = %v", want, tt.Texts())
		}
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
	c.bitmap.ReleasePixels()
}
