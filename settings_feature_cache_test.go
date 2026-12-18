package main

import (
	"os"
	"path/filepath"
	"testing"
)

func TestAIMCPQuickActionSettingsUseCache(t *testing.T) {
	savedCfg := aiCurrentConfig()
	defer aiConfigure(savedCfg)
	defer func() {
		aiRT.mu.Lock()
		aiRT.dir = ""
		aiRT.mu.Unlock()
	}()

	dir := t.TempDir()
	writeUTF16Settings(t, dir,
		"[AI]\r\nenabled=1\r\nprovider=claude\r\nmodel=claude-test\r\nbaseUrl=http://localhost:11434/v1\r\n"+
			"[MCP]\r\nenabled=on\r\ntools.fake=1\r\n"+
			"[QuickActions]\r\nenabled=1\r\n"+
			"[Extensions]\r\nenabled=true\r\n")
	l := newLauncherWith(dir)
	if !hasCommand(l, "nanocast:ai-chat") || aiCurrentConfig().Provider != aiAnthropic ||
		aiCurrentConfig().Model != "claude-test" {
		t.Errorf("AI config = %+v", aiCurrentConfig())
	}
	if !hasCommand(l, "nanocast:mcp") {
		t.Error("MCP command missing from cached [MCP] enabled=on")
	}
	if !hasCommand(l, "nanocast:fix-grammar") {
		t.Error("quick action command missing from cached [QuickActions] enabled=1")
	}
	if !extensionsEnabledSetting() {
		t.Error("Extensions enabled should read from settings cache")
	}
	if !chatServerToolsEnabled("fake") || chatServerToolsEnabled("other") {
		t.Error("MCP tools opt-in should read from settings cache")
	}
	if err := setSetting("MCP", "tools.fake", "0"); err != nil {
		t.Fatal(err)
	}
	if chatServerToolsEnabled("fake") {
		t.Error("MCP tools opt-in did not follow setSetting")
	}
	// The chat UI file helpers agree with the cache format.
	path := filepath.Join(dir, "settings.ini")
	if chatServerToolsEnabledFile(path, "fake") {
		t.Error("file helper saw tools.fake=1 after setSetting wrote 0")
	}
	setChatServerToolsEnabledFile(path, "fake", true)
	if !chatServerToolsEnabledFile(path, "fake") {
		t.Error("file helper did not write tools.fake=1")
	}
	// Enabling AI via the cache adds its commands after a reload.
	if err := setSetting("AI", "enabled", "0"); err != nil {
		t.Fatal(err)
	}
	l.applyReloadedSettings()
	if hasCommand(l, "nanocast:ai-chat") {
		t.Error("AI command remained after enabled=0")
	}
	_ = os.Remove(path)
}
