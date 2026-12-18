package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestChatTitlesAndIDs(t *testing.T) {
	if titleFrom("") != "New Chat" || titleFrom("   \n\t ") != "New Chat" ||
		titleFrom("  hello\nworld  ") != "hello world" {
		t.Error("titleFrom basics")
	}
	title := titleFrom(strings.Repeat("a", 80))
	if len([]rune(title)) != 60 || !strings.HasSuffix(title, "…") {
		t.Errorf("long title = %q", title)
	}
	id := newChatID()
	if !validChatID(id) {
		t.Errorf("newId = %q", id)
	}
	if newChatID() == id {
		t.Error("newId repeated")
	}
	if validChatID("") || validChatID("../escape") || validChatID("a/b") || validChatID("ABC") {
		t.Error("invalid IDs accepted")
	}
	if !validChatID("abc-123_x") {
		t.Error("valid ID rejected")
	}
}

func TestChatStorage(t *testing.T) {
	dir := t.TempDir()
	c := chatConversation{
		ID:      newChatID(),
		Title:   `Test "chat"`,
		Created: 100,
		Updated: 200,
		Messages: []chatMessage{
			{Role: "user", Text: "Hello\nworld ☺", State: "complete"},
			{Role: "assistant", Text: "**Bold** and `code`\nline 2", State: "complete"},
		},
	}
	if !saveConversation(dir, c) {
		t.Fatal("saveConversation failed")
	}
	raw, err := readBoundedFile(chatPath(dir, c.ID), 32<<20)
	if err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(string(raw), `Hello\nworld`) {
		t.Errorf("raw missing escaped newline: %s", raw)
	}
	if strings.Contains(string(raw), `\u263a`) {
		t.Errorf("raw escaped UTF-8: %s", raw)
	}
	loaded, ok := loadConversation(dir, c.ID)
	if !ok || loaded.ID != c.ID || loaded.Title != c.Title || loaded.Created != 100 ||
		loaded.Updated != 200 || len(loaded.Messages) != 2 {
		t.Fatalf("loaded = %#v ok=%v", loaded, ok)
	}
	if loaded.Messages[0].Text != c.Messages[0].Text || loaded.Messages[1].Text != c.Messages[1].Text {
		t.Errorf("message text mismatch: %#v", loaded.Messages)
	}
	if loaded.Messages[1].Role != "assistant" || loaded.Messages[1].State != "complete" {
		t.Errorf("message 1 = %#v", loaded.Messages[1])
	}

	older := c
	older.ID = newChatID()
	older.Title = "Older"
	older.Updated = 50
	older.Messages = []chatMessage{{Role: "user", Text: "first", State: "complete"}}
	if !saveConversation(dir, older) {
		t.Fatal("save older failed")
	}
	all := listConversations(dir)
	if len(all) != 2 || all[0].ID != c.ID || all[1].ID != older.ID {
		t.Errorf("list ordering = %#v", all)
	}

	c.Messages = append(c.Messages, chatMessage{Role: "assistant", Text: "tab\there \"quote\" back\\slash 😀", State: "complete"})
	c.Updated = 300
	if !saveConversation(dir, c) {
		t.Fatal("save with escapes failed")
	}
	again, ok := loadConversation(dir, c.ID)
	if !ok || again.Messages[len(again.Messages)-1].Text != c.Messages[len(c.Messages)-1].Text {
		t.Errorf("escape round trip failed: %#v ok=%v", again.Messages, ok)
	}

	withTools := chatConversation{
		ID:      newChatID(),
		Title:   "Tools",
		Created: 400,
		Updated: 400,
		Messages: []chatMessage{
			{Role: "user", Text: "run", State: "complete"},
			{Role: "assistant", Text: "Checking", State: "complete", ToolCalls: []chatToolCall{{ID: "call_1", Name: "echo", ArgumentsJSON: `{"text":"hi"}`}}},
			{Role: "tool", Text: "echo: hi", State: "complete", ToolCallID: "call_1", ToolName: "echo", ToolError: true},
		},
	}
	if !saveConversation(dir, withTools) {
		t.Fatal("save tools failed")
	}
	loadedTools, ok := loadConversation(dir, withTools.ID)
	if !ok || len(loadedTools.Messages) != 3 {
		t.Fatalf("loadedTools = %#v ok=%v", loadedTools, ok)
	}
	calls := loadedTools.Messages[1].ToolCalls
	if len(calls) != 1 || calls[0].ID != "call_1" || calls[0].Name != "echo" || calls[0].ArgumentsJSON != `{"text":"hi"}` {
		t.Errorf("tool calls = %#v", calls)
	}
	toolMsg := loadedTools.Messages[2]
	if toolMsg.Role != "tool" || toolMsg.ToolCallID != "call_1" || toolMsg.ToolName != "echo" || !toolMsg.ToolError {
		t.Errorf("tool message = %#v", toolMsg)
	}
	if !deleteConversation(dir, withTools.ID) {
		t.Error("deleteConversation failed")
	}
	if _, ok := loadConversation(dir, "../bad"); ok {
		t.Error("path traversal accepted")
	}
	if _, ok := loadConversation(dir, newChatID()); ok {
		t.Error("missing conversation loaded")
	}
	if _, ok := parseConversation("{not json}"); ok {
		t.Error("invalid json parsed")
	}
	if _, ok := parseConversation(`{"id":"../x","title":"","created":0,"updated":0,"messages":[]}`); ok {
		t.Error("invalid id parsed")
	}
	if !deleteConversation(dir, older.ID) {
		t.Error("delete older failed")
	}
	if _, ok := loadConversation(dir, older.ID); ok {
		t.Error("older still loads")
	}
	if !deleteConversation(dir, c.ID) {
		t.Error("delete c failed")
	}
	if got := listConversations(dir); len(got) != 0 {
		t.Errorf("list after deletes = %#v", got)
	}
	// MkdirAll/save still works when the directory is fresh.
	fresh := filepath.Join(t.TempDir(), "chats")
	if !saveConversation(fresh, c) {
		t.Error("save into fresh directory failed")
	}
	if entries, err := os.ReadDir(fresh); err != nil || len(entries) != 1 {
		t.Errorf("fresh dir = %v %v", entries, err)
	}
}

func TestChatCompactPreview(t *testing.T) {
	if got := compactPreview("  a\n\n b\tc  ", 20); got != "a b c" {
		t.Errorf("preview = %q", got)
	}
	if compactPreview("abcdef", 6) != "abcdef" || compactPreview("abcdef", 4) != "abc…" {
		t.Error("preview cut mismatch")
	}
	if compactPreview("   ", 5) != "" {
		t.Error("blank preview not empty")
	}
}
