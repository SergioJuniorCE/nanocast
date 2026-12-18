// AI chat history: conversations stored as one JSON file per conversation
// under the config directory's chats folder. Port of the C++ aichat.h
// reference (Markdown rendering uses MyGo's ui/markdown package).
package main

import (
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync/atomic"
	"time"
	"unicode"
)

type chatToolCall struct {
	ID            string `json:"id"`
	Name          string `json:"name"`
	ArgumentsJSON string `json:"arguments"`
}

type chatMessage struct {
	Role       string         `json:"role"` // "user", "assistant" or "tool"
	Text       string         `json:"text"`
	State      string         `json:"state"` // "complete", "streaming" or "failed"
	ToolCalls  []chatToolCall `json:"toolCalls,omitempty"`
	ToolCallID string         `json:"toolCallId,omitempty"`
	ToolName   string         `json:"toolName,omitempty"`
	ToolError  bool           `json:"toolError,omitempty"`
}

type chatConversation struct {
	ID       string        `json:"id"`
	Title    string        `json:"title"`
	Created  int64         `json:"created"`
	Updated  int64         `json:"updated"`
	Messages []chatMessage `json:"messages"`
}

func chatNowSeconds() int64 { return time.Now().Unix() }

func validChatID(id string) bool {
	if id == "" || len(id) > 64 {
		return false
	}
	for i := 0; i < len(id); i++ {
		c := id[i]
		if (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' {
			continue
		}
		return false
	}
	return true
}

var chatIDCounter atomic.Uint64

func newChatID() string {
	var buf [12]byte
	if _, err := rand.Read(buf[:]); err == nil {
		return hex.EncodeToString(buf[:])
	}
	// Fallback if the system random source is unavailable.
	return strconv.FormatInt(time.Now().UnixNano()^int64(chatIDCounter.Add(1)*0x9E3779B97F4A7C15), 16)
}

// titleFrom folds the first line to one line, at most 60 characters, as
// upstream names a new conversation.
func titleFrom(text string) string {
	var folded []rune
	space := false
	for _, c := range strings.TrimSpace(text) {
		if unicode.IsSpace(c) {
			space = len(folded) > 0
			continue
		}
		if space {
			folded = append(folded, ' ')
		}
		space = false
		folded = append(folded, c)
	}
	if len(folded) == 0 {
		return "New Chat"
	}
	if len(folded) > 60 {
		return string(folded[:59]) + "…"
	}
	return string(folded)
}

func displayChatTitle(c chatConversation) string {
	if c.Title == "" {
		return "New Chat"
	}
	return c.Title
}

func conversationJSON(c chatConversation) string {
	var out strings.Builder
	enc := json.NewEncoder(&out)
	enc.SetEscapeHTML(false)
	enc.SetIndent("", "  ")
	_ = enc.Encode(c)
	return out.String()
}

func rawStringField(obj map[string]json.RawMessage, key string) (string, bool) {
	raw, ok := obj[key]
	if !ok {
		return "", false
	}
	var s string
	if err := json.Unmarshal(raw, &s); err != nil {
		return "", false
	}
	return s, true
}

func parseConversation(text string) (chatConversation, bool) {
	var c chatConversation
	var root map[string]json.RawMessage
	if err := json.Unmarshal([]byte(text), &root); err != nil || root == nil {
		return c, false
	}
	id, ok := rawStringField(root, "id")
	if !ok || !validChatID(id) {
		return c, false
	}
	title, ok := rawStringField(root, "title")
	if !ok {
		return c, false
	}
	createdRaw, hasCreated := root["created"]
	updatedRaw, hasUpdated := root["updated"]
	if !hasCreated || !hasUpdated {
		return c, false
	}
	parseInt := func(raw json.RawMessage) (int64, bool) {
		var n json.Number
		dec := json.NewDecoder(strings.NewReader(string(raw)))
		dec.UseNumber()
		if err := dec.Decode(&n); err != nil {
			return 0, false
		}
		v, err := n.Int64()
		if err != nil {
			// Accept other JSON number forms as C++'s i() would.
			f, ferr := n.Float64()
			if ferr != nil {
				return 0, false
			}
			return int64(f), true
		}
		return v, true
	}
	created, ok := parseInt(createdRaw)
	if !ok {
		return c, false
	}
	updated, ok := parseInt(updatedRaw)
	if !ok {
		return c, false
	}
	messagesRaw, hasMessages := root["messages"]
	if !hasMessages {
		return c, false
	}
	var rawMessages []map[string]json.RawMessage
	if err := json.Unmarshal(messagesRaw, &rawMessages); err != nil || rawMessages == nil && strings.TrimSpace(string(messagesRaw)) != "[]" {
		return c, false
	}
	// Array elements that are not objects must reject the file.
	var probe []json.RawMessage
	if err := json.Unmarshal(messagesRaw, &probe); err != nil {
		return c, false
	}
	for _, itemRaw := range probe {
		var item map[string]json.RawMessage
		if err := json.Unmarshal(itemRaw, &item); err != nil || item == nil {
			return c, false
		}
		role, ok := rawStringField(item, "role")
		if !ok || (role != "user" && role != "assistant" && role != "tool") {
			return c, false
		}
		msgText, ok := rawStringField(item, "text")
		if !ok {
			return c, false
		}
		m := chatMessage{Role: role, Text: msgText, State: "complete"}
		if state, ok := rawStringField(item, "state"); ok {
			m.State = state
		}
		if callsRaw, ok := item["toolCalls"]; ok {
			var calls []json.RawMessage
			if err := json.Unmarshal(callsRaw, &calls); err != nil {
				return c, false
			}
			for _, entryRaw := range calls {
				var entry map[string]json.RawMessage
				if err := json.Unmarshal(entryRaw, &entry); err != nil || entry == nil {
					return c, false
				}
				callID, ok1 := rawStringField(entry, "id")
				name, ok2 := rawStringField(entry, "name")
				args, ok3 := rawStringField(entry, "arguments")
				if !ok1 || !ok2 || !ok3 {
					return c, false
				}
				m.ToolCalls = append(m.ToolCalls, chatToolCall{ID: callID, Name: name, ArgumentsJSON: args})
			}
		}
		if v, ok := rawStringField(item, "toolCallId"); ok {
			m.ToolCallID = v
		}
		if v, ok := rawStringField(item, "toolName"); ok {
			m.ToolName = v
		}
		if errRaw, ok := item["toolError"]; ok {
			var b bool
			if err := json.Unmarshal(errRaw, &b); err == nil {
				m.ToolError = b
			}
		}
		c.Messages = append(c.Messages, m)
	}
	c.ID = id
	c.Title = title
	c.Created = created
	c.Updated = updated
	return c, true
}

func chatPath(dir, id string) string {
	return filepath.Join(dir, id+".json")
}

func saveConversation(dir string, c chatConversation) bool {
	if !validChatID(c.ID) {
		return false
	}
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return false
	}
	return writeFileAtomic(chatPath(dir, c.ID), []byte(conversationJSON(c))) == nil
}

func loadConversation(dir, id string) (chatConversation, bool) {
	var c chatConversation
	if !validChatID(id) {
		return c, false
	}
	data, err := readBoundedFile(chatPath(dir, id), 32<<20)
	if err != nil {
		return c, false
	}
	parsed, ok := parseConversation(string(data))
	if !ok || parsed.ID != id {
		return c, false
	}
	return parsed, true
}

func listConversations(dir string) []chatConversation {
	var out []chatConversation
	entries, err := os.ReadDir(dir)
	if err != nil {
		return out
	}
	for _, entry := range entries {
		if entry.IsDir() {
			continue
		}
		name := entry.Name()
		if len(name) <= 5 || !strings.HasSuffix(name, ".json") {
			continue
		}
		id := name[:len(name)-5]
		if c, ok := loadConversation(dir, id); ok {
			out = append(out, c)
		}
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].Updated != out[j].Updated {
			return out[i].Updated > out[j].Updated
		}
		return out[i].ID > out[j].ID
	})
	return out
}

func deleteConversation(dir, id string) bool {
	if !validChatID(id) {
		return false
	}
	err := os.Remove(chatPath(dir, id))
	return err == nil || os.IsNotExist(err)
}

// compactPreview folds whitespace to one line and cuts long text with an
// ellipsis.
func compactPreview(text string, maxChars int) string {
	var folded []rune
	space := false
	for _, c := range strings.TrimSpace(text) {
		if unicode.IsSpace(c) {
			space = len(folded) > 0
			continue
		}
		if space {
			folded = append(folded, ' ')
		}
		space = false
		folded = append(folded, c)
	}
	if len(folded) > maxChars {
		keep := maxChars
		if keep > 0 {
			keep--
		}
		return string(folded[:keep]) + "…"
	}
	return string(folded)
}
