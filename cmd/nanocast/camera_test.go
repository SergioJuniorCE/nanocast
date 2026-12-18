package main

import (
	"bytes"
	"image/png"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestCameraFrames(t *testing.T) {
	source := cameraFrame{
		width: 2, height: 2,
		bgra: []byte{0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255, 255, 255, 255, 255},
	}
	var out cameraFrame
	if !cameraConvertToFrame(source.bgra, 2, 2, 8, false, &out) {
		t.Fatal("convert source failed")
	}
	if out.width != 2 || out.height != 2 || !bytes.Equal(out.bgra, source.bgra) {
		t.Errorf("convert source = %+v", out)
	}
	if !cameraConvertToFrame(source.bgra, 2, 2, 8, true, &out) {
		t.Fatal("convert mirrored failed")
	}
	if out.bgra[0] != 0 || out.bgra[1] != 255 || out.bgra[2] != 0 ||
		out.bgra[4] != 0 || out.bgra[5] != 0 || out.bgra[6] != 255 ||
		out.bgra[8] != 255 || out.bgra[9] != 255 || out.bgra[10] != 255 ||
		out.bgra[12] != 255 || out.bgra[13] != 0 || out.bgra[14] != 0 {
		t.Errorf("mirrored pixels = %v", out.bgra)
	}

	bottomUp := []byte{255, 0, 0, 0, 255, 255, 255, 0, 0, 0, 255, 0, 0, 255, 0, 0}
	topRow := bottomUp[8:]
	if !cameraConvertToFrame(topRow, 2, 2, -8, false, &out) {
		t.Fatal("convert bottom-up failed")
	}
	if out.bgra[0] != 0 || out.bgra[1] != 0 || out.bgra[2] != 255 || out.bgra[3] != 255 ||
		out.bgra[4] != 0 || out.bgra[5] != 255 || out.bgra[6] != 0 || out.bgra[7] != 255 ||
		out.bgra[8] != 255 || out.bgra[9] != 0 || out.bgra[10] != 0 || out.bgra[11] != 255 {
		t.Errorf("bottom-up pixels = %v", out.bgra)
	}

	padded := []byte{1, 2, 3, 0, 4, 5, 6, 0, 9, 9, 9, 9, 7, 8, 9, 0, 10, 11, 12, 0, 9, 9, 9, 9}
	if !cameraConvertToFrame(padded, 2, 2, 12, false, &out) {
		t.Fatal("convert padded failed")
	}
	if out.bgra[0] != 1 || out.bgra[4] != 4 || out.bgra[8] != 7 || out.bgra[12] != 10 {
		t.Errorf("padded pixels = %v", out.bgra)
	}

	if cameraConvertToFrame(nil, 2, 2, 8, false, &out) ||
		cameraConvertToFrame(source.bgra, 0, 2, 8, false, &out) ||
		cameraConvertToFrame(source.bgra, 2, 2, 4, false, &out) ||
		cameraConvertToFrame(source.bgra, 2, 2, -4, false, &out) {
		t.Error("invalid geometry accepted")
	}

	copyFrame := source
	copyFrame.bgra = append([]byte(nil), source.bgra...)
	cameraMirrorFrame(&copyFrame)
	if copyFrame.bgra[0] != 0 || copyFrame.bgra[1] != 255 || copyFrame.bgra[2] != 0 ||
		copyFrame.bgra[4] != 0 || copyFrame.bgra[5] != 0 || copyFrame.bgra[6] != 255 {
		t.Errorf("mirrorFrame = %v", copyFrame.bgra)
	}
}

func TestCameraAspectFit(t *testing.T) {
	cases := []struct {
		iw, ih, aw, ah int
		want           cameraRect
	}{
		{640, 480, 560, 315, cameraRect{70, 0, 490, 315}},
		{480, 640, 560, 315, cameraRect{162, 0, 398, 315}},
		{100, 50, 300, 300, cameraRect{0, 75, 300, 225}},
		{0, 50, 300, 300, cameraRect{}},
	}
	for _, c := range cases {
		if got := cameraAspectFitRect(c.iw, c.ih, c.aw, c.ah); got != c.want {
			t.Errorf("aspectFit(%d,%d,%d,%d) = %+v, want %+v", c.iw, c.ih, c.aw, c.ah, got, c.want)
		}
	}
}

func TestCameraFrameSelection(t *testing.T) {
	if got := cameraLargestFrame(nil); got.width != 0 || got.height != 0 {
		t.Errorf("empty = %+v", got)
	}
	if got := cameraLargestFrame([]cameraFrameSize{{0, 0}, {-640, 480}, {640, 0}}); got.width != 0 {
		t.Errorf("invalid = %+v", got)
	}
	if got := cameraLargestFrame([]cameraFrameSize{{640, 480}}); got.width != 640 {
		t.Errorf("single = %+v", got)
	}
	if got := cameraLargestFrame([]cameraFrameSize{{640, 480}, {1920, 1080}, {1280, 720}, {1920, 1080}}); got.width != 1920 || got.height != 1080 {
		t.Errorf("best = %+v", got)
	}
	if got := cameraLargestFrame([]cameraFrameSize{{1080, 1920}, {2560, 720}}); got.width != 1080 || got.height != 1920 {
		t.Errorf("portrait = %+v", got)
	}
	if got := cameraLargestFrame([]cameraFrameSize{{1000, 1200}, {1200, 1000}}); got.width != 1200 || got.height != 1000 {
		t.Errorf("tie = %+v", got)
	}
}

func TestCameraNaming(t *testing.T) {
	when := time.Date(2026, 12, 4, 9, 5, 7, 0, time.Local)
	if got := cameraPhotoFileName(when, 0); got != "Camera-20261204-090507.png" {
		t.Errorf("name = %q", got)
	}
	if got := cameraPhotoFileName(when, 2); got != "Camera-20261204-090507-2.png" {
		t.Errorf("name 2 = %q", got)
	}
	if got := cameraPhotoFileName(when, 10); got != "Camera-20261204-090507-10.png" {
		t.Errorf("name 10 = %q", got)
	}
}

func TestCameraErrors(t *testing.T) {
	cases := []struct {
		hr   uint32
		want cameraStatus
	}{
		{0, cameraStatusOk},
		{0x80070005, cameraStatusDenied},
		{0xC00DABE0, cameraStatusNoCamera},
		{0xC00D3EA3, cameraStatusInUse},
		{0xC00D3EA2, cameraStatusInUse},
		{0xC00D4E24, cameraStatusInUse},
		{0x80070020, cameraStatusInUse},
		{0x800700AA, cameraStatusInUse},
		{0x80004005, cameraStatusFailed},
	}
	for _, c := range cases {
		if got := cameraClassify(c.hr); got != c.want {
			t.Errorf("classify(%#x) = %v, want %v", c.hr, got, c.want)
		}
	}
	if !bytes.Contains([]byte(cameraMessage(cameraStatusNoCamera)), []byte("No camera")) ||
		!bytes.Contains([]byte(cameraMessage(cameraStatusDenied)), []byte("access")) ||
		!bytes.Contains([]byte(cameraMessage(cameraStatusInUse)), []byte("in use")) ||
		!bytes.Contains([]byte(cameraMessage(cameraStatusFailed)), []byte("Couldn't")) {
		t.Error("messages lack expected words")
	}
}

func TestCameraSettings(t *testing.T) {
	section := func(entries ...string) string {
		out := ""
		for i, e := range entries {
			if i > 0 {
				out += "\x00"
			}
			out += e
		}
		return out
	}
	if cameraEnabledFromSection("") || cameraEnabledFromSection("enabled=0") || cameraEnabledFromSection("other=1") || cameraEnabledFromSection("enabled=false") {
		t.Error("disabled section enabled")
	}
	for _, s := range []string{"enabled=1", "Enabled = Yes", "enabled=on", "enabled=true", section("other=1", "enabled=true")} {
		if !cameraEnabledFromSection(s) {
			t.Errorf("%q not enabled", s)
		}
	}
}

func TestCameraPngSave(t *testing.T) {
	raw := []byte{10, 20, 30, 0, 40, 50, 60, 0, 70, 80, 90, 0, 100, 110, 120, 0}
	var frame cameraFrame
	if !cameraConvertToFrame(raw, 2, 2, 8, false, &frame) {
		t.Fatal("convert failed")
	}
	dir := t.TempDir()
	when := time.Date(2026, 12, 14, 13, 14, 15, 0, time.Local)
	path, ok := cameraSavePng(dir, when, frame)
	if !ok || path != filepath.Join(dir, "Camera-20261214-131415.png") {
		t.Fatalf("savePng = %q %v", path, ok)
	}
	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	img, err := png.Decode(bytes.NewReader(data))
	if err != nil {
		t.Fatal(err)
	}
	if img.Bounds().Dx() != 2 || img.Bounds().Dy() != 2 {
		t.Errorf("png size = %v", img.Bounds())
	}
	// Source was BGRX (10,20,30) -> RGB(30,20,10).
	r, g, b, _ := img.At(0, 0).RGBA()
	if r>>8 != 30 || g>>8 != 20 || b>>8 != 10 {
		t.Errorf("top-left pixel = %d,%d,%d", r>>8, g>>8, b>>8)
	}
	path2, ok := cameraSavePng(dir, when, frame)
	if !ok || path2 != filepath.Join(dir, "Camera-20261214-131415-2.png") {
		t.Errorf("savePng 2 = %q %v", path2, ok)
	}
	path3, ok := cameraSavePng(dir, when, frame)
	if !ok || path3 != filepath.Join(dir, "Camera-20261214-131415-3.png") {
		t.Errorf("savePng 3 = %q %v", path3, ok)
	}
}
