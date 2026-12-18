package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestMCPFeatureAndScreen(t *testing.T) {
	dir := t.TempDir()
	writeSettings(t, dir, "[MCP]\nenabled=1\n")
	l := newLauncherWith(dir)
	l.hide = func() {}
	if !hasCommand(l, "nanocast:mcp") {
		t.Fatal("MCP Servers command missing when enabled")
	}
	if err := l.commandByID("nanocast:mcp").run(); err != nil {
		t.Fatal(err)
	}
	sc := l.topScreen()
	if sc == nil || sc.title != "Search MCP…" {
		t.Fatalf("screen = %#v", sc)
	}
	rows := l.screenResults(sc, "")
	if len(rows) != 1 || !strings.Contains(rows[0].title, "No MCP servers") {
		t.Errorf("empty MCP rows = %#v", rows)
	}
	l.pop()

	// With a config file, servers are listed with Stopped/Disabled status.
	cfg := `{"mcpServers":{"Files":{"command":"node.exe","args":["server.js"]},"Off":{"command":"x.exe","disabled":true}}}`
	if err := os.WriteFile(filepath.Join(dir, "mcp.json"), []byte(cfg), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := l.commandByID("nanocast:mcp").run(); err != nil {
		t.Fatal(err)
	}
	rows = l.screenResults(l.topScreen(), "")
	if len(rows) != 2 || rows[0].title != "Files" || rows[0].right != "Stopped" ||
		rows[1].title != "Off" || rows[1].right != "Disabled" {
		t.Errorf("MCP server rows = %#v", rows)
	}
	l.pop()
}
