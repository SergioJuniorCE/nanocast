package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/egoist/mygo/ui"
)

func TestMCPScreenToolsToggleWritesSettings(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "settings.ini")
	initial := "; comment\n[MCP]\nenabled=1\ntools.other=1\n[General]\nhotkey=Alt+Space\n"
	if err := os.WriteFile(path, []byte(initial), 0o600); err != nil {
		t.Fatal(err)
	}
	if chatServerToolsEnabledFile(path, "fake") {
		t.Error("tools.fake should be off initially")
	}
	setChatServerToolsEnabledFile(path, "fake", true)
	if !chatServerToolsEnabledFile(path, "fake") {
		t.Error("tools.fake should be on after write")
	}
	textBytes, _ := os.ReadFile(path)
	text := string(textBytes)
	for _, want := range []string{"; comment", "[MCP]", "enabled=1", "tools.other=1", "tools.fake=1", "[General]", "hotkey=Alt+Space"} {
		if !strings.Contains(text, want) {
			t.Errorf("settings lost %q after toggle:\n%s", want, text)
		}
	}
	setChatServerToolsEnabledFile(path, "fake", false)
	if chatServerToolsEnabledFile(path, "fake") || !func() bool { b, _ := os.ReadFile(path); return strings.Contains(string(b), "tools.fake=0") }() {
		b, _ := os.ReadFile(path)
		t.Errorf("toggle off failed:\n%s", string(b))
	}
}

func TestChatToolAliasAndBuildRequest(t *testing.T) {
	used := map[string]bool{}
	if got := chatToolAlias("fake", "echo", used); got != "mcp__fake__echo" {
		t.Errorf("alias = %q", got)
	}
	if got := chatToolAlias("fake", "echo", used); got != "mcp__fake__echo_2" {
		t.Errorf("duplicate alias = %q", got)
	}
	long := chatToolAlias("srv", strings.Repeat("x", 100), used)
	if len(long) != 64 || !strings.HasPrefix(long, "mcp__srv__") {
		t.Errorf("long alias = %q (%d)", long, len(long))
	}
	if got := chatToolAlias("srv", "a b/c", map[string]bool{}); got != "mcp__srv__a_b_c" {
		t.Errorf("sanitized alias = %q", got)
	}

	s := &aiChatState{current: chatConversation{Messages: []chatMessage{
		{Role: "user", Text: "run echo"},
		{Role: "assistant", Text: "old", State: "streaming"},
		{Role: "assistant", Text: "Checking", State: "complete", ToolCalls: []chatToolCall{{ID: "call_1", Name: "echo", ArgumentsJSON: `{"text":"hi"}`}}},
		{Role: "tool", Text: "echo: hi", State: "complete", ToolCallID: "call_1"},
		{Role: "tool", Text: "ignored", State: "failed", ToolCallID: "call_2"},
	}}}
	req := s.buildRequest()
	if len(req.Messages) != 3 {
		t.Fatalf("request messages = %#v", req.Messages)
	}
	if req.Messages[0].Role != "user" || req.Messages[1].Role != "assistant" ||
		len(req.Messages[1].ToolCalls) != 1 || req.Messages[1].ToolCalls[0].ArgumentsJSON != `{"text":"hi"}` {
		t.Errorf("assistant request message = %#v", req.Messages[1])
	}
	if req.Messages[2].Role != "tool" || req.Messages[2].ToolCallID != "call_1" {
		t.Errorf("tool request message = %#v", req.Messages[2])
	}
}

func TestAIChatViewHeadless(t *testing.T) {
	dir := t.TempDir()
	// One saved conversation and one configured MCP server.
	conv := chatConversation{
		ID: newChatID(), Title: "Greeting", Created: 1, Updated: 2,
		Messages: []chatMessage{
			{Role: "user", Text: "Hello there", State: "complete"},
			{Role: "assistant", Text: "**Hi** from the test", State: "complete"},
		},
	}
	if !saveConversation(filepath.Join(dir, "chats"), conv) {
		t.Fatal("save conversation failed")
	}
	mcpCfg := `{"mcpServers":{"Fake":{"command":"x.exe"}}}`
	if err := writeFileAtomic(filepath.Join(dir, "mcp.json"), []byte(mcpCfg)); err != nil {
		t.Fatal(err)
	}
	savedCfg := aiCurrentConfig()
	defer aiConfigure(savedCfg)
	l := newLauncherWith(dir)
	s := newAIChatState(l)
	tt := ui.NewTester(s.chatView, 860, 600)
	tt.Frame()
	if !tt.HasText("Greeting") || !tt.HasText("New Chat") || !tt.HasText("MCP Tools") {
		t.Errorf("chat texts = %v", tt.Texts())
	}
	if !tt.HasText("You") || !tt.HasText("AI") {
		t.Errorf("transcript labels missing: %v", tt.Texts())
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}

	// A new chat starts empty with the hint; an approval panel shows on demand.
	s.newChat()
	tt.Frame()
	if !tt.HasText("Start a conversation. Type a message below and press Enter.") {
		t.Errorf("empty chat hint missing: %v", tt.Texts())
	}
	s.showApproval(aiToolCall{ID: "c1", Name: "mcp__fake__echo", ArgumentsJSON: `{"text":"hi"}`},
		aiChatToolBinding{aiName: "mcp__fake__echo", mcpName: "echo", serverName: "Fake"})
	tt.Frame()
	if !tt.HasText("Allow once") || !tt.HasText("Always allow in chat") || !tt.HasText("Deny") {
		t.Errorf("approval buttons missing: %v", tt.Texts())
	}
	if !strings.Contains(strings.Join(tt.Texts(), " "), "Allow tool echo (Fake)?") {
		t.Errorf("approval text missing: %v", tt.Texts())
	}
	s.hideApproval()
}
