package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"unicode/utf16"
)

func writeUTF16Settings(t *testing.T, dir, text string) {
	t.Helper()
	units := utf16.Encode([]rune(text))
	data := make([]byte, 2+len(units)*2)
	data[0], data[1] = 0xFF, 0xFE
	for i, u := range units {
		data[2+i*2] = byte(u)
		data[3+i*2] = byte(u >> 8)
	}
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), data, 0o644); err != nil {
		t.Fatal(err)
	}
}

func TestFeatureConfigAndSystemConfirmUseSettingsCache(t *testing.T) {
	dir := t.TempDir()
	writeUTF16Settings(t, dir,
		"[General]\r\nconfirmSystemCommands=0\r\n"+
			"[Quicklinks]\r\nSearch Google=https://www.google.com/search?q={query}\r\n"+
			"[Commands]\r\nSay=cmd.exe /d /c echo {query}\r\n"+
			"[Fallbacks]\r\nitems=nanocast:snippets, quicklink:Search Google\r\n")
	l := newLauncherWith(dir)
	cfg := featureConfigFor(l)
	if len(cfg.quicklinks) != 1 || cfg.quicklinks[0].id != "quicklink:Search Google" {
		t.Fatalf("quicklinks = %+v", cfg.quicklinks)
	}
	if len(cfg.custom) != 1 || cfg.custom[0].id != "command:Say" {
		t.Fatalf("custom commands = %+v", cfg.custom)
	}
	if cfg.fallbackItems != "nanocast:snippets, quicklink:Search Google" {
		t.Errorf("fallbackItems = %q", cfg.fallbackItems)
	}
	if got := systemConfirmSetting(); got != "0" {
		t.Errorf("confirmSystemCommands = %q, want 0", got)
	}
	if systemShouldConfirm(systemAction{confirms: true}, systemConfirmSetting()) {
		t.Error("system commands should not confirm when confirmSystemCommands=0")
	}
	// A reload refreshes the feature cache and the confirm setting from the
	// same shared cache.
	if err := setSetting("General", "confirmSystemCommands", "1"); err != nil {
		t.Fatal(err)
	}
	if got := systemConfirmSetting(); got != "1" {
		t.Errorf("confirmSystemCommands after reload = %q", got)
	}
	l.applyReloadedSettings()
	if cfg2 := featureConfigFor(l); cfg2 == cfg {
		t.Error("feature config cache was not refreshed after settings reload")
	}
}

func TestSettingsDecodeFallsBackToANSI(t *testing.T) {
	raw := []byte("; caf\xe9 legacy\r\n[General]\r\nhotkey=Alt+Space\r\n")
	if got := decodeSettingsText(raw); !strings.Contains(got, "caf\u00e9 legacy") {
		t.Errorf("ANSI settings decoded as %q", got)
	}
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), raw, 0o644); err != nil {
		t.Fatal(err)
	}
	newLauncherWith(dir)
	if got := settingString("General", "hotkey", ""); got != "Alt+Space" {
		t.Errorf("hotkey from ANSI settings = %q", got)
	}
	if snap := settingsSnapshot(); !strings.Contains(snap, "caf\u00e9 legacy") {
		t.Errorf("cached ANSI settings = %q", snap)
	}
}
