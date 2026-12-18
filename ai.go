// AI provider layer: settings, DPAPI key storage, request bodies, SSE decoders
// and streaming HTTP. Port of the C++ ai.h reference.
package main

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"sort"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unicode/utf8"
)

const (
	aiUserAgent       = "NanoCast-Windows"
	aiCancelled       = "Cancelled"
	aiMaxOutputTokens = 32000
)

type aiProvider int

const (
	aiOpenAICompatible aiProvider = iota
	aiAnthropic
)

type aiConfig struct {
	Enabled  bool
	Provider aiProvider
	Model    string
	BaseURL  string
	APIKey   string // loaded from the DPAPI file, never from settings.ini
}

func aiDefaultBaseURL(p aiProvider) string {
	if p == aiAnthropic {
		return "https://api.anthropic.com"
	}
	return "https://api.openai.com/v1"
}

func aiProviderID(p aiProvider) string {
	if p == aiAnthropic {
		return "anthropic"
	}
	return "openai-compatible"
}

func aiParseProvider(value string) aiProvider {
	v := strings.ToLower(strings.TrimSpace(value))
	if v == "anthropic" || v == "claude" {
		return aiAnthropic
	}
	return aiOpenAICompatible
}

func aiParseBool(value string) bool {
	v := strings.ToLower(strings.TrimSpace(value))
	return v == "1" || v == "on" || v == "true" || v == "yes"
}

// aiParseSettings reads the [AI] section lines. Unknown keys and apiKey are
// ignored: keys never belong in settings.ini.
func aiParseSettings(section []string, config *aiConfig) {
	config.Enabled = false
	config.Provider = aiOpenAICompatible
	config.Model = ""
	config.BaseURL = ""
	config.APIKey = ""
	for _, raw := range section {
		line := strings.TrimSpace(strings.ReplaceAll(raw, "\x00", "\n"))
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := strings.ToLower(strings.TrimSpace(line[:eq]))
		value := strings.TrimSpace(line[eq+1:])
		switch key {
		case "enabled":
			config.Enabled = aiParseBool(value)
		case "provider":
			config.Provider = aiParseProvider(value)
		case "model":
			config.Model = value
		case "baseurl", "base_url":
			config.BaseURL = value
		}
	}
	if config.BaseURL == "" {
		config.BaseURL = aiDefaultBaseURL(config.Provider)
	}
}

var (
	aiConfigMu   sync.Mutex
	aiConfigSlot aiConfig
)

func aiConfigure(config aiConfig) {
	aiConfigMu.Lock()
	aiConfigSlot = config
	aiConfigMu.Unlock()
}

func aiCurrentConfig() aiConfig {
	aiConfigMu.Lock()
	defer aiConfigMu.Unlock()
	return aiConfigSlot
}

// ---- DPAPI key storage ---------------------------------------------------
//
// File layout: "TCK1" then a CryptProtectData blob of count + length-prefixed
// UTF-8 name/key pairs. Platform protection lives in ai_keys_*.go.

func aiStoreKeys(path string, keys map[string]string) bool {
	if path == "" {
		return false
	}
	names := make([]string, 0, len(keys))
	for name := range keys {
		names = append(names, name)
	}
	sort.Strings(names)
	var payload []byte
	put32 := func(v uint32) {
		payload = append(payload, byte(v), byte(v>>8), byte(v>>16), byte(v>>24))
	}
	put32(uint32(len(names)))
	for _, name := range names {
		key := keys[name]
		if len(name) > 0xFFFF || len(key) > 0xFFFF {
			return false
		}
		put32(uint32(len(name)))
		payload = append(payload, name...)
		put32(uint32(len(key)))
		payload = append(payload, key...)
	}
	blob, ok := dpapiProtect(payload, "NanoCast AI keys")
	if !ok {
		return false
	}
	file := append([]byte("TCK1"), blob...)
	temp := path + ".tmp"
	if err := writeFileAtomicBytes(temp, path, file); err != nil {
		return false
	}
	return true
}

func aiLoadKeys(path string) map[string]string {
	keys := map[string]string{}
	if path == "" {
		return keys
	}
	file, err := readBoundedFile(path, 1<<20)
	if err != nil || len(file) < 8 || string(file[:4]) != "TCK1" {
		return keys
	}
	payload, ok := dpapiUnprotect(file[4:])
	if !ok {
		return keys
	}
	at := 0
	get32 := func() (uint32, bool) {
		if at+4 > len(payload) {
			return 0, false
		}
		v := uint32(payload[at]) | uint32(payload[at+1])<<8 | uint32(payload[at+2])<<16 | uint32(payload[at+3])<<24
		at += 4
		return v, true
	}
	getString := func() (string, bool) {
		n, ok := get32()
		if !ok || at+int(n) > len(payload) || int(n) < 0 {
			return "", false
		}
		v := string(payload[at : at+int(n)])
		at += int(n)
		return v, true
	}
	count, ok := get32()
	if !ok || count > 256 {
		return map[string]string{}
	}
	for range count {
		name, ok1 := getString()
		key, ok2 := getString()
		if !ok1 || !ok2 {
			return map[string]string{}
		}
		keys[name] = key
	}
	return keys
}

func aiStoredKey(path, name string) string {
	return aiLoadKeys(path)[name]
}

func aiSetStoredKey(path, name, key string) bool {
	keys := aiLoadKeys(path)
	if key == "" {
		delete(keys, name)
	} else {
		keys[name] = key
	}
	return aiStoreKeys(path, keys)
}

// aiLoadStoredKey updates the configured key for the current provider from the
// DPAPI file.
func aiLoadStoredKey(path string) {
	c := aiCurrentConfig()
	c.APIKey = aiStoredKey(path, aiProviderID(c.Provider))
	aiConfigure(c)
}

func aiSaveAPIKey(path, key string) bool {
	c := aiCurrentConfig()
	if !aiSetStoredKey(path, aiProviderID(c.Provider), strings.TrimSpace(key)) {
		return false
	}
	aiLoadStoredKey(path)
	return true
}

// ---- Request bodies ------------------------------------------------------

type aiTool struct {
	Name           string
	Description    string
	ParametersJSON string // JSON Schema object
}

type aiToolCall struct {
	ID            string
	Name          string
	ArgumentsJSON string
}

type aiMessage struct {
	Role       string // "user", "assistant", "system" or "tool"
	Text       string
	ToolCalls  []aiToolCall // assistant tool calls
	ToolCallID string       // tool result: id of the call it answers
	ToolError  bool         // tool result: MCP isError
}

type aiRequest struct {
	System   string
	Messages []aiMessage
	Model    string // empty uses the configured model
	Tools    []aiTool
}

func aiAppendJSONString(out *strings.Builder, s string) {
	out.WriteByte('"')
	for i := 0; i < len(s); i++ {
		c := s[i]
		switch c {
		case '"':
			out.WriteString(`\"`)
		case '\\':
			out.WriteString(`\\`)
		case '\b':
			out.WriteString(`\b`)
		case '\f':
			out.WriteString(`\f`)
		case '\n':
			out.WriteString(`\n`)
		case '\r':
			out.WriteString(`\r`)
		case '\t':
			out.WriteString(`\t`)
		default:
			if c < 0x20 {
				fmt.Fprintf(out, `\u%04x`, c)
			} else {
				out.WriteByte(c)
			}
		}
	}
	out.WriteByte('"')
}

func aiTrimmedASCII(s string) string {
	a, b := 0, len(s)
	for a < b && s[a] <= ' ' {
		a++
	}
	for b > a && s[b-1] <= ' ' {
		b--
	}
	return s[a:b]
}

// aiJSONObjectOr embeds untrusted JSON (schemas, tool arguments) only after
// checking it is an object.
func aiJSONObjectOr(raw, fallback string) string {
	trimmed := aiTrimmedASCII(raw)
	if trimmed == "" || trimmed[0] != '{' || !json.Valid([]byte(trimmed)) {
		return fallback
	}
	return trimmed
}

func aiBlank(s string) bool {
	return strings.TrimSpace(s) == ""
}

func aiAppendTools(out *strings.Builder, provider aiProvider, tools []aiTool) {
	out.WriteString(`,"tools":[`)
	for i, tool := range tools {
		if i > 0 {
			out.WriteByte(',')
		}
		if provider == aiAnthropic {
			out.WriteString(`{"name":`)
			aiAppendJSONString(out, tool.Name)
			if !aiBlank(tool.Description) {
				out.WriteString(`,"description":`)
				aiAppendJSONString(out, tool.Description)
			}
			out.WriteString(`,"input_schema":`)
			out.WriteString(aiJSONObjectOr(tool.ParametersJSON, `{"type":"object"}`))
			out.WriteByte('}')
		} else {
			out.WriteString(`{"type":"function","function":{"name":`)
			aiAppendJSONString(out, tool.Name)
			if !aiBlank(tool.Description) {
				out.WriteString(`,"description":`)
				aiAppendJSONString(out, tool.Description)
			}
			out.WriteString(`,"parameters":`)
			out.WriteString(aiJSONObjectOr(tool.ParametersJSON, `{"type":"object"}`))
			out.WriteString(`}}`)
		}
	}
	out.WriteByte(']')
}

func aiRequestBody(provider aiProvider, request aiRequest) string {
	var out strings.Builder
	model := strings.TrimSpace(request.Model)
	if provider == aiAnthropic {
		var systemParts []string
		if !aiBlank(request.System) {
			systemParts = append(systemParts, strings.TrimSpace(request.System))
		}
		for _, m := range request.Messages {
			if strings.ToLower(m.Role) == "system" && !aiBlank(m.Text) {
				systemParts = append(systemParts, strings.TrimSpace(m.Text))
			}
		}
		system := strings.Join(systemParts, "\n\n")
		out.WriteString(`{"model":`)
		aiAppendJSONString(&out, model)
		fmt.Fprintf(&out, `,"max_tokens":%d,"stream":true`, aiMaxOutputTokens)
		if system != "" {
			out.WriteString(`,"system":`)
			aiAppendJSONString(&out, system)
		}
		if len(request.Tools) > 0 {
			aiAppendTools(&out, provider, request.Tools)
		}
		type anthropicMessage struct {
			role        string
			text        string
			blocks      bool
			toolResults bool
			parts       []string
		}
		var messages []anthropicMessage
		for _, m := range request.Messages {
			role := strings.ToLower(m.Role)
			if role == "system" {
				continue
			}
			if role == "tool" {
				if len(messages) == 0 || messages[len(messages)-1].role != "user" ||
					!messages[len(messages)-1].blocks || !messages[len(messages)-1].toolResults {
					messages = append(messages, anthropicMessage{role: "user", blocks: true, toolResults: true})
				}
				var block strings.Builder
				block.WriteString(`{"type":"tool_result","tool_use_id":`)
				aiAppendJSONString(&block, m.ToolCallID)
				block.WriteString(`,"content":`)
				aiAppendJSONString(&block, m.Text)
				if m.ToolError {
					block.WriteString(`,"is_error":true`)
				}
				block.WriteByte('}')
				last := &messages[len(messages)-1]
				last.parts = append(last.parts, block.String())
				continue
			}
			if role == "assistant" && len(m.ToolCalls) > 0 {
				entry := anthropicMessage{role: "assistant", blocks: true}
				if !aiBlank(m.Text) {
					var part strings.Builder
					part.WriteString(`{"type":"text","text":`)
					aiAppendJSONString(&part, m.Text)
					part.WriteByte('}')
					entry.parts = append(entry.parts, part.String())
				}
				for _, call := range m.ToolCalls {
					var part strings.Builder
					part.WriteString(`{"type":"tool_use","id":`)
					aiAppendJSONString(&part, call.ID)
					part.WriteString(`,"name":`)
					aiAppendJSONString(&part, call.Name)
					part.WriteString(`,"input":`)
					part.WriteString(aiJSONObjectOr(call.ArgumentsJSON, `{}`))
					part.WriteByte('}')
					entry.parts = append(entry.parts, part.String())
				}
				messages = append(messages, entry)
				continue
			}
			if aiBlank(m.Text) {
				continue
			}
			if role != "assistant" {
				role = "user"
			}
			messages = append(messages, anthropicMessage{role: role, text: m.Text})
		}
		out.WriteString(`,"messages":[`)
		for i, m := range messages {
			if i > 0 {
				out.WriteByte(',')
			}
			out.WriteString(`{"role":`)
			aiAppendJSONString(&out, m.role)
			out.WriteString(`,"content":`)
			if m.blocks {
				out.WriteByte('[')
				out.WriteString(strings.Join(m.parts, ","))
				out.WriteByte(']')
			} else {
				aiAppendJSONString(&out, m.text)
			}
			out.WriteByte('}')
		}
		out.WriteString(`]}`)
		return out.String()
	}
	out.WriteString(`{"model":`)
	aiAppendJSONString(&out, model)
	out.WriteString(`,"stream":true`)
	if len(request.Tools) > 0 {
		aiAppendTools(&out, provider, request.Tools)
	}
	out.WriteString(`,"messages":[`)
	first := true
	next := func() {
		if !first {
			out.WriteByte(',')
		}
		first = false
	}
	if !aiBlank(request.System) {
		next()
		out.WriteString(`{"role":"system","content":`)
		aiAppendJSONString(&out, request.System)
		out.WriteByte('}')
	}
	for _, m := range request.Messages {
		role := strings.ToLower(m.Role)
		if role == "tool" {
			next()
			out.WriteString(`{"role":"tool","tool_call_id":`)
			aiAppendJSONString(&out, m.ToolCallID)
			out.WriteString(`,"content":`)
			aiAppendJSONString(&out, m.Text)
			out.WriteByte('}')
			continue
		}
		if role == "assistant" {
			hasText, hasCalls := !aiBlank(m.Text), len(m.ToolCalls) > 0
			if !hasText && !hasCalls {
				continue
			}
			next()
			out.WriteString(`{"role":"assistant"`)
			if hasText {
				out.WriteString(`,"content":`)
				aiAppendJSONString(&out, m.Text)
			} else {
				out.WriteString(`,"content":null`)
			}
			if hasCalls {
				out.WriteString(`,"tool_calls":[`)
				for k, call := range m.ToolCalls {
					if k > 0 {
						out.WriteByte(',')
					}
					out.WriteString(`{"id":`)
					aiAppendJSONString(&out, call.ID)
					out.WriteString(`,"type":"function","function":{"name":`)
					aiAppendJSONString(&out, call.Name)
					out.WriteString(`,"arguments":`)
					aiAppendJSONString(&out, call.ArgumentsJSON)
					out.WriteString(`}}`)
				}
				out.WriteByte(']')
			}
			out.WriteByte('}')
			continue
		}
		if role != "system" && role != "user" {
			role = "user"
		}
		if aiBlank(m.Text) {
			continue
		}
		next()
		out.WriteString(`{"role":`)
		aiAppendJSONString(&out, role)
		out.WriteString(`,"content":`)
		aiAppendJSONString(&out, m.Text)
		out.WriteByte('}')
	}
	out.WriteString(`]}`)
	return out.String()
}

// ---- Endpoint URLs -------------------------------------------------------

func aiEndsWithFold(s, suffix string) bool {
	return len(s) >= len(suffix) && strings.EqualFold(s[len(s)-len(suffix):], suffix)
}

// aiEndpointURL strips a trailing slash, then appends the provider's path
// unless it is already there, as upstream does.
func aiEndpointURL(provider aiProvider, configuredBase string) string {
	base := strings.TrimSpace(configuredBase)
	if base == "" {
		base = aiDefaultBaseURL(provider)
	}
	base = strings.TrimRight(base, "/")
	if provider == aiAnthropic {
		if aiEndsWithFold(base, "/messages") {
			return base
		}
		return base + "/v1/messages"
	}
	if aiEndsWithFold(base, "/chat/completions") {
		return base
	}
	return base + "/chat/completions"
}

func aiIsLoopbackHost(host string) bool {
	return strings.EqualFold(host, "localhost") || host == "127.0.0.1" || host == "::1" || host == "[::1]"
}

// aiCrackEndpoint validates the endpoint and returns host, target (path and
// query). Remote plain HTTP is refused, as upstream does.
func aiCrackEndpoint(raw string) (string, string, error) {
	if raw == "" || len(raw) >= 4096 {
		return "", "", fmt.Errorf("Enter a valid provider base URL.")
	}
	u, err := url.Parse(raw)
	if err != nil || (u.Scheme != "http" && u.Scheme != "https") || u.Host == "" {
		return "", "", fmt.Errorf("Enter a valid provider base URL.")
	}
	host := u.Hostname()
	target := u.EscapedPath()
	if target == "" {
		target = "/"
	}
	if u.RawQuery != "" {
		target += "?" + u.RawQuery
	}
	if u.Scheme != "https" && !aiIsLoopbackHost(host) {
		return "", "", fmt.Errorf("Remote AI providers require an HTTPS base URL.")
	}
	return host, target, nil
}

// ---- SSE parsing ---------------------------------------------------------

type aiSSEParser struct {
	buffer string
}

func (p *aiSSEParser) feed(data []byte) []string {
	p.buffer += string(data)
	var payloads []string
	for {
		frame, ok := p.takeFrame()
		if !ok {
			break
		}
		if payload, ok := aiSSEPayload(frame); ok {
			payloads = append(payloads, payload)
		}
	}
	return payloads
}

func (p *aiSSEParser) finish() []string {
	var payloads []string
	if p.buffer != "" {
		if payload, ok := aiSSEPayload(p.buffer); ok {
			payloads = append(payloads, payload)
		}
		p.buffer = ""
	}
	return payloads
}

func (p *aiSSEParser) takeFrame() (string, bool) {
	lf := strings.Index(p.buffer, "\n\n")
	crlf := strings.Index(p.buffer, "\r\n\r\n")
	pos, skip := -1, 0
	if lf >= 0 && (crlf < 0 || lf < crlf) {
		pos, skip = lf, 2
	} else if crlf >= 0 {
		pos, skip = crlf, 4
	}
	if pos < 0 {
		return "", false
	}
	frame := p.buffer[:pos]
	p.buffer = p.buffer[pos+skip:]
	return frame, true
}

func aiSSEPayload(frame string) (string, bool) {
	text := strings.ReplaceAll(frame, "\r\n", "\n")
	var dataLines []string
	start := 0
	for {
		end := strings.IndexByte(text[start:], '\n')
		var line string
		if end < 0 {
			line = text[start:]
		} else {
			line = text[start : start+end]
		}
		if strings.HasPrefix(line, ":") {
			// comment
		} else if line == "data" {
			dataLines = append(dataLines, "")
		} else if strings.HasPrefix(line, "data:") {
			value := line[5:]
			if strings.HasPrefix(value, " ") {
				value = value[1:]
			}
			dataLines = append(dataLines, value)
		}
		if end < 0 {
			break
		}
		start += end + 1
	}
	if len(dataLines) == 0 {
		return "", false
	}
	return strings.Join(dataLines, "\n"), true
}

// ---- Streaming decoders --------------------------------------------------

func aiFindMessageIn(v any, depth int) string {
	if depth >= 8 {
		return ""
	}
	switch t := v.(type) {
	case []any:
		for _, item := range t {
			if found := aiFindMessageIn(item, depth+1); found != "" {
				return found
			}
		}
		return ""
	case string:
		text := strings.TrimSpace(t)
		if text == "" || text[0] == '<' {
			return ""
		}
		return text
	case map[string]any:
		for _, key := range []string{"message", "detail", "msg", "error_message"} {
			if found, ok := t[key]; ok {
				if text := aiFindMessageIn(found, depth+1); text != "" {
					return text
				}
			}
		}
		if errNode, ok := t["error"]; ok {
			switch errNode.(type) {
			case string, map[string]any:
				if text := aiFindMessageIn(errNode, depth+1); text != "" {
					return text
				}
			}
		}
		return ""
	}
	return ""
}

func aiParseJSONAny(text string) (any, bool) {
	dec := json.NewDecoder(strings.NewReader(text))
	dec.UseNumber()
	var v any
	if err := dec.Decode(&v); err != nil {
		return nil, false
	}
	// Reject trailing content, matching the C++ strict parser.
	var extra any
	if err := dec.Decode(&extra); err != io.EOF {
		return nil, false
	}
	return v, true
}

func aiProviderMessage(body string) string {
	parsed, ok := aiParseJSONAny(body)
	if !ok {
		return ""
	}
	return aiFindMessageIn(parsed, 0)
}

func aiRedact(text, secret string) string {
	if len(secret) < 8 {
		return text
	}
	at := 0
	for {
		i := strings.Index(text[at:], secret)
		if i < 0 {
			break
		}
		at += i
		text = text[:at] + "[redacted]" + text[at+len(secret):]
		at += len("[redacted]")
	}
	return text
}

func aiKeptMessage(text, secret string) string {
	text = aiRedact(text, secret)
	if utf8.RuneCountInString(text) > 600 {
		runes := []rune(text)
		text = string(runes[:600]) + "..."
	}
	return text
}

func aiStatusDescription(status int, retryAfter, body, secret string) string {
	var line string
	switch status {
	case 401, 403:
		line = "API key rejected - check it in Settings."
	case 429:
		digits := retryAfter != ""
		for i := 0; i < len(retryAfter); i++ {
			if retryAfter[i] < '0' || retryAfter[i] > '9' {
				digits = false
				break
			}
		}
		if digits {
			line = "Rate limit reached - retry after " + retryAfter + " seconds."
		} else {
			line = "Rate limit reached - try again later."
		}
	default:
		if status >= 500 && status <= 599 {
			line = fmt.Sprintf("The provider is temporarily unavailable (HTTP %d).", status)
		} else {
			line = fmt.Sprintf("The provider rejected the model or request (HTTP %d).", status)
		}
	}
	said := aiKeptMessage(aiProviderMessage(body), secret)
	if said == "" {
		return line
	}
	return line + "\n\n" + said
}

type aiDecoder struct {
	provider  aiProvider
	secret    string
	parser    aiSSEParser
	terminal  bool
	toolCalls map[int]*aiToolCall
}

func newAIDecoder(provider aiProvider, secret string) *aiDecoder {
	return &aiDecoder{provider: provider, secret: secret, toolCalls: map[int]*aiToolCall{}}
}

func (d *aiDecoder) isTerminal() bool { return d.terminal }

func (d *aiDecoder) feed(data []byte) ([]string, error) {
	if d.terminal {
		return nil, nil
	}
	var deltas []string
	for _, payload := range d.parser.feed(data) {
		if err := d.decode(payload, &deltas); err != nil {
			return deltas, err
		}
		if d.terminal {
			break
		}
	}
	return deltas, nil
}

func (d *aiDecoder) finish() ([]string, error) {
	if d.terminal {
		return nil, nil
	}
	var deltas []string
	for _, payload := range d.parser.finish() {
		if err := d.decode(payload, &deltas); err != nil {
			return deltas, err
		}
		if d.terminal {
			break
		}
	}
	return deltas, nil
}

func (d *aiDecoder) ensureCall(index int) *aiToolCall {
	call, ok := d.toolCalls[index]
	if !ok {
		call = &aiToolCall{}
		d.toolCalls[index] = call
	}
	return call
}

func (d *aiDecoder) toolCallsList() []aiToolCall {
	indices := make([]int, 0, len(d.toolCalls))
	for i := range d.toolCalls {
		indices = append(indices, i)
	}
	sort.Ints(indices)
	out := make([]aiToolCall, 0, len(indices))
	for _, i := range indices {
		out = append(out, *d.toolCalls[i])
	}
	return out
}

func (d *aiDecoder) fail(message string) error {
	d.terminal = true
	return fmt.Errorf("%s", message)
}

func (d *aiDecoder) decode(payload string, deltas *[]string) error {
	if d.provider == aiOpenAICompatible {
		return d.decodeOpenAI(payload, deltas)
	}
	return d.decodeAnthropic(payload, deltas)
}

func aiJSONInt(v any) (int, bool) {
	n, ok := v.(json.Number)
	if !ok {
		return 0, false
	}
	if i, err := n.Int64(); err == nil {
		return int(i), true
	}
	if f, err := n.Float64(); err == nil {
		return int(f), true
	}
	return 0, false
}

func (d *aiDecoder) decodeOpenAI(payload string, deltas *[]string) error {
	if payload == "[DONE]" {
		d.terminal = true
		return nil
	}
	parsed, ok := aiParseJSONAny(payload)
	obj, isObject := parsed.(map[string]any)
	if !ok || !isObject {
		return d.fail("The provider returned malformed streaming data.")
	}
	if errNode, exists := obj["error"]; exists && errNode != nil {
		said := aiKeptMessage(aiFindMessageIn(errNode, 0), d.secret)
		if said == "" {
			said = aiKeptMessage(aiProviderMessage(payload), d.secret)
		}
		if said == "" {
			said = "The provider stopped the response with an error."
		}
		return d.fail(said)
	}
	choices, ok := obj["choices"].([]any)
	if ok && len(choices) > 0 {
		choice, _ := choices[0].(map[string]any)
		delta, _ := choice["delta"].(map[string]any)
		if delta != nil {
			if content, ok := delta["content"].(string); ok && content != "" {
				*deltas = append(*deltas, content)
			}
			if calls, ok := delta["tool_calls"].([]any); ok {
				for _, rawEntry := range calls {
					entry, ok := rawEntry.(map[string]any)
					if !ok {
						continue
					}
					index, ok := aiJSONInt(entry["index"])
					if !ok {
						index = len(d.toolCalls)
					}
					call := d.ensureCall(index)
					if id, ok := entry["id"].(string); ok && id != "" {
						call.ID = id
					}
					if fn, ok := entry["function"].(map[string]any); ok {
						if name, ok := fn["name"].(string); ok {
							call.Name += name
						}
						if args, ok := fn["arguments"].(string); ok {
							call.ArgumentsJSON += args
						}
					}
				}
			}
		}
	}
	return nil
}

func (d *aiDecoder) decodeAnthropic(payload string, deltas *[]string) error {
	parsed, ok := aiParseJSONAny(payload)
	obj, isObject := parsed.(map[string]any)
	if !ok || !isObject {
		return d.fail("The provider returned malformed streaming data.")
	}
	typ, _ := obj["type"].(string)
	if typ == "message_stop" {
		d.terminal = true
		return nil
	}
	if typ == "error" {
		errNode, hasErr := obj["error"]
		said := ""
		if hasErr {
			said = aiKeptMessage(aiFindMessageIn(errNode, 0), d.secret)
		}
		if said == "" && hasErr {
			if errObj, ok := errNode.(map[string]any); ok {
				et, _ := errObj["type"].(string)
				if et == "authentication_error" {
					said = "API key rejected - check it in Settings."
				} else if et == "rate_limit_error" {
					said = "Rate limit reached - try again later."
				}
			}
		}
		if said == "" {
			said = "The provider stopped the response with an error."
		}
		return d.fail(said)
	}
	if typ == "content_block_start" {
		block, _ := obj["content_block"].(map[string]any)
		if block != nil {
			if bt, _ := block["type"].(string); bt == "tool_use" {
				index, ok := aiJSONInt(obj["index"])
				if !ok {
					index = len(d.toolCalls)
				}
				call := d.ensureCall(index)
				if id, ok := block["id"].(string); ok {
					call.ID = id
				}
				if name, ok := block["name"].(string); ok {
					call.Name = name
				}
				if input, ok := block["input"].(map[string]any); ok && len(input) > 0 {
					// Re-encode through the original raw object to preserve key order
					// where possible; the parsed map's order is not guaranteed.
					if raw := aiRawSubObject(payload, "content_block", "input"); raw != "" {
						call.ArgumentsJSON = raw
					}
				}
			}
		}
	}
	if typ == "content_block_delta" {
		if delta, ok := obj["delta"].(map[string]any); ok {
			dt, _ := delta["type"].(string)
			if dt == "input_json_delta" {
				if partial, ok := delta["partial_json"].(string); ok && partial != "" {
					index, ok := aiJSONInt(obj["index"])
					if !ok {
						index = 0
					}
					d.ensureCall(index).ArgumentsJSON += partial
				}
				return nil
			}
			if dt == "text_delta" {
				if text, ok := delta["text"].(string); ok && text != "" {
					*deltas = append(*deltas, text)
				}
			}
		}
	}
	return nil
}

// aiRawSubObject returns compact raw JSON of payload.<key>.<subkey> when it is
// a JSON object, preserving the provider's key order.
func aiRawSubObject(payload, key, subkey string) string {
	var root map[string]json.RawMessage
	if json.Unmarshal([]byte(payload), &root) != nil {
		return ""
	}
	var block map[string]json.RawMessage
	if json.Unmarshal(root[key], &block) != nil {
		return ""
	}
	raw := aiTrimmedASCII(string(block[subkey]))
	if raw == "" || raw[0] != '{' || !json.Valid([]byte(raw)) {
		return ""
	}
	var buf bytes.Buffer
	if json.Compact(&buf, []byte(raw)) != nil {
		return raw
	}
	return buf.String()
}

// ---- Streaming over HTTP -------------------------------------------------

type aiStreamHandle struct {
	cancelled atomic.Bool
	cancelFn  context.CancelFunc
	mu        sync.Mutex
	toolCalls []aiToolCall
}

func (h *aiStreamHandle) cancel() {
	if h == nil {
		return
	}
	h.cancelled.Store(true)
	if h.cancelFn != nil {
		h.cancelFn()
	}
}

func (h *aiStreamHandle) collectedToolCalls() []aiToolCall {
	if h == nil {
		return nil
	}
	h.mu.Lock()
	defer h.mu.Unlock()
	return append([]aiToolCall(nil), h.toolCalls...)
}

var aiHTTPClient = &http.Client{
	Transport: &http.Transport{
		Proxy: http.ProxyFromEnvironment,
		DialContext: (&net.Dialer{
			Timeout: 10 * time.Second,
		}).DialContext,
		TLSHandshakeTimeout:   10 * time.Second,
		ResponseHeaderTimeout: 20 * time.Second,
		ForceAttemptHTTP2:     true,
	},
}

// aiStream starts the request on a goroutine. Callbacks run on that goroutine;
// onDone is called exactly once, with aiCancelled if cancel was called before
// completion, or "" on success.
func aiStream(request aiRequest, onDelta func(string), onDone func(string)) *aiStreamHandle {
	ctx, cancel := context.WithCancel(context.Background())
	handle := &aiStreamHandle{cancelFn: cancel}
	cfg := aiCurrentConfig()
	req := request
	if strings.TrimSpace(req.Model) == "" {
		req.Model = cfg.Model
	}
	go func() {
		done := func(errMsg string) {
			if handle.cancelled.Load() {
				errMsg = aiCancelled
			}
			if onDone != nil {
				onDone(errMsg)
			}
		}
		if !cfg.Enabled {
			done("AI is turned off. Set enabled=1 under [AI] in settings.ini.")
			return
		}
		if strings.TrimSpace(req.Model) == "" {
			done("No AI model is set. Add model= under [AI] in settings.ini.")
			return
		}
		endpoint := aiEndpointURL(cfg.Provider, cfg.BaseURL)
		_, _, err := aiCrackEndpoint(endpoint)
		if err != nil {
			done(err.Error())
			return
		}
		body := aiRequestBody(cfg.Provider, req)
		if len(body) > 8<<20 {
			done("The AI request is too large.")
			return
		}
		httpReq, err := http.NewRequestWithContext(ctx, http.MethodPost, endpoint, strings.NewReader(body))
		if err != nil {
			done("The provider could not be reached.")
			return
		}
		httpReq.Header.Set("Content-Type", "application/json")
		httpReq.Header.Set("Accept", "text/event-stream")
		httpReq.Header.Set("User-Agent", aiUserAgent)
		if cfg.Provider == aiAnthropic {
			if cfg.APIKey != "" {
				httpReq.Header.Set("x-api-key", cfg.APIKey)
			}
			httpReq.Header.Set("anthropic-version", "2023-06-01")
		} else if cfg.APIKey != "" {
			httpReq.Header.Set("Authorization", "Bearer "+cfg.APIKey)
		}
		resp, err := aiHTTPClient.Do(httpReq)
		if err != nil {
			done("The provider could not be reached.")
			return
		}
		defer resp.Body.Close()
		if resp.StatusCode != http.StatusOK {
			errBody, _ := io.ReadAll(io.LimitReader(resp.Body, 8000))
			retryAfter := resp.Header.Get("Retry-After")
			done(aiStatusDescription(resp.StatusCode, retryAfter, string(errBody), cfg.APIKey))
			return
		}
		decoder := newAIDecoder(cfg.Provider, cfg.APIKey)
		failed := false
		errorText := ""
		buf := make([]byte, 8192)
		for !handle.cancelled.Load() && !decoder.isTerminal() {
			n, readErr := resp.Body.Read(buf)
			if n > 0 {
				deltas, decodeErr := decoder.feed(buf[:n])
				if decodeErr != nil {
					failed = true
					errorText = decodeErr.Error()
					if errorText == "" {
						errorText = "The provider returned malformed streaming data."
					}
					break
				}
				for _, delta := range deltas {
					if !handle.cancelled.Load() && onDelta != nil {
						onDelta(delta)
					}
				}
			}
			if readErr != nil {
				if readErr != io.EOF && !handle.cancelled.Load() {
					failed = true
					errorText = "The network connection was lost."
				}
				break
			}
			if decoder.isTerminal() {
				break
			}
		}
		if !failed && !handle.cancelled.Load() && !decoder.isTerminal() {
			deltas, decodeErr := decoder.finish()
			if decodeErr != nil {
				failed = true
				errorText = decodeErr.Error()
			} else {
				for _, delta := range deltas {
					if !handle.cancelled.Load() && onDelta != nil {
						onDelta(delta)
					}
				}
				if !decoder.isTerminal() {
					failed = true
					errorText = "The connection closed before the response completed."
				}
			}
		}
		if !failed && !handle.cancelled.Load() {
			calls := decoder.toolCallsList()
			handle.mu.Lock()
			handle.toolCalls = calls
			handle.mu.Unlock()
		}
		if failed {
			done(errorText)
		} else {
			done("")
		}
	}()
	return handle
}
