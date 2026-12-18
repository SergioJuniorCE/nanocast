package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestSettingsUIIniStore(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "settings.ini")
	os.WriteFile(path, []byte("; top\n[General]\n; keep me\nhotkey=Alt+Space\nunknown=1\n\n[Aliases]\n; alias=target\nvs=Visual Studio Code\nold=Gone\n\n[Other]\nx=1\n"), 0o644)
	configureSettings(dir)
	s := &suiIniStore{}
	s.Set("General", "hotkey", "Ctrl+Space")
	if v, _ := s.Get("General", "hotkey"); v != "Ctrl+Space" {
		t.Errorf("pending Get = %q", v)
	}
	if err := s.Save(); err != nil {
		t.Fatal(err)
	}
	if err := s.ReplaceSection("Aliases", []suiEntry{{"vs", "Visual Studio Code"}, {"n", "Notepad"}}); err != nil {
		t.Fatal(err)
	}
	data, _ := os.ReadFile(path)
	got := string(data)
	for _, want := range []string{"; keep me", "hotkey=Ctrl+Space", "unknown=1", "; alias=target", "n=Notepad", "[Other]\nx=1"} {
		if !strings.Contains(strings.ReplaceAll(got, "\r\n", "\n"), want) {
			t.Errorf("missing %q in:\n%s", want, got)
		}
	}
	if strings.Contains(got, "old=Gone") {
		t.Errorf("removed alias kept:\n%s", got)
	}
	if e := s.Entries("Aliases"); len(e) != 2 || e[1].Value != "Notepad" {
		t.Errorf("entries = %v", e)
	}
}
