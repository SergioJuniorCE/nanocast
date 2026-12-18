//go:build windows

package main

import (
	"os"
	"path/filepath"
	"testing"
)

func TestDictationCommandFollowsSettings(t *testing.T) {
	dir := t.TempDir()
	l := newLauncherWith(dir)
	if l.commandByID("nanocast:dictation") != nil {
		t.Fatal("dictation command shown by default")
	}
	settingsPath := filepath.Join(dir, "settings.ini")
	if err := os.WriteFile(settingsPath, []byte("[Dictation]\nenabled=1\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l = newLauncherWith(dir)
	cmd := l.commandByID("nanocast:dictation")
	if cmd == nil || cmd.title != "Start Dictation" {
		t.Fatalf("dictation command missing when enabled: %+v", cmd)
	}
	if err := os.WriteFile(settingsPath, []byte("[Dictation]\nenabled=0\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l = newLauncherWith(dir)
	if l.commandByID("nanocast:dictation") != nil {
		t.Error("dictation command shown when disabled")
	}
}

func TestDictationSettingsReloadCancelsSession(t *testing.T) {
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte("[Dictation]\nenabled=1\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l := newLauncherWith(dir)
	src := &dictationSource{state: newDictationSessionState()}
	src.state.start()
	saved := dictationActive
	dictationActive = src
	t.Cleanup(func() { dictationActive = saved })
	if err := setSetting("Dictation", "enabled", "0"); err != nil {
		t.Fatal(err)
	}
	l.applyReloadedSettings()
	if !src.cancelRequested.Load() || src.snapshot().phase != dictationCancelled {
		t.Fatalf("disabled dictation left session active: cancel=%v phase=%v", src.cancelRequested.Load(), src.snapshot().phase)
	}
}
