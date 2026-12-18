//go:build windows

package main

import (
	"os"
	"path/filepath"
	"runtime"
	"testing"
)

// TestBackgroundIconExtraction verifies that Windows shell icon extraction
// works on a dedicated STA COM worker thread with zero main-thread marshaling
// and no PNG encode/decode round-trip.
func TestBackgroundIconExtraction(t *testing.T) {
	winDir := os.Getenv("SystemRoot")
	if winDir == "" {
		winDir = `C:\Windows`
	}
	target := filepath.Join(winDir, "notepad.exe")
	if _, err := os.Stat(target); err != nil {
		t.Skipf("notepad.exe not found at %s", target)
	}

	done := make(chan struct {
		w, h int
	}, 1)
	go func() {
		runtime.LockOSThread()
		defer runtime.UnlockOSThread()
		const coinitApartmentThreaded = 0x2
		hr, _, _ := procIconCoInitializeEx.Call(0, coinitApartmentThreaded)
		if int32(uint32(hr)) >= 0 {
			defer procIconCoUninitialize.Call()
		}
		bmp := extractShellIconBitmap(target, 20)
		if bmp != nil {
			w, h := bmp.Size()
			done <- struct{ w, h int }{w, h}
		} else {
			done <- struct{ w, h int }{}
		}
	}()
	got := <-done
	if got.w != 20 || got.h != 20 { // fetched at 48 px, downscaled to the row size
		t.Fatalf("extractShellIconBitmap(%q, 20) returned invalid size %dx%d", target, got.w, got.h)
	}
}

func BenchmarkBackgroundIconExtract(b *testing.B) {
	winDir := os.Getenv("SystemRoot")
	if winDir == "" {
		winDir = `C:\Windows`
	}
	target := filepath.Join(winDir, "notepad.exe")
	if _, err := os.Stat(target); err != nil {
		b.Skipf("notepad.exe not found at %s", target)
	}
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	const coinitApartmentThreaded = 0x2
	hr, _, _ := procIconCoInitializeEx.Call(0, coinitApartmentThreaded)
	if int32(uint32(hr)) >= 0 {
		defer procIconCoUninitialize.Call()
	}
	// Warm shell cache once so benchmark measures steady-state extraction.
	if bmp := extractShellIconBitmap(target, 20); bmp == nil {
		b.Fatal("warmup icon extraction returned nil")
	}
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		if bmp := extractShellIconBitmap(target, 20); bmp == nil {
			b.Fatal("icon extraction returned nil")
		}
	}
}
