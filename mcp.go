// Model Context Protocol client: JSON-RPC framing, config parsing (Claude
// Desktop mcpServers and upstream array shapes), tool flattening, and stdio +
// Streamable HTTP transports. Port of the C++ mcp.h reference.
package main

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

const (
	mcpProtocolVersion = "2025-06-18"
	mcpOutputLimit     = 8 * 1024 * 1024
	mcpMaxConfigBytes  = 1 << 20
	mcpClientVersion   = "1.0.0"
)

// ---- small ordered JSON DOM ----

type mcpJSONKind int

const (
	mcpJSONNull mcpJSONKind = iota
	mcpJSONBool
	mcpJSONNumber
	mcpJSONString
	mcpJSONArray
	mcpJSONObject
)

type mcpJSON struct {
	Kind mcpJSONKind
	Bool bool
	Num  string
	Str  string
	Arr  []*mcpJSON
	Keys []string
	Vals map[string]*mcpJSON
}

func (j *mcpJSON) get(key string) *mcpJSON {
	if j == nil || j.Kind != mcpJSONObject {
		return nil
	}
	return j.Vals[key]
}

func (j *mcpJSON) getInt() (int64, bool) {
	if j == nil || j.Kind != mcpJSONNumber {
		return 0, false
	}
	v, err := strconv.ParseInt(j.Num, 10, 64)
	if err != nil {
		return 0, false
	}
	return v, true
}

func parseMCPValue(dec *json.Decoder) (*mcpJSON, error) {
	tok, err := dec.Token()
	if err != nil {
		return nil, err
	}
	switch t := tok.(type) {
	case json.Delim:
		switch t {
		case '{':
			j := &mcpJSON{Kind: mcpJSONObject, Vals: map[string]*mcpJSON{}}
			for dec.More() {
				keyTok, err := dec.Token()
				if err != nil {
					return nil, err
				}
				key, ok := keyTok.(string)
				if !ok {
					return nil, errors.New("object key is not a string")
				}
				child, err := parseMCPValue(dec)
				if err != nil {
					return nil, err
				}
				if _, exists := j.Vals[key]; !exists {
					j.Keys = append(j.Keys, key)
				}
				j.Vals[key] = child
			}
			if _, err := dec.Token(); err != nil {
				return nil, err
			}
			return j, nil
		case '[':
			j := &mcpJSON{Kind: mcpJSONArray}
			for dec.More() {
				child, err := parseMCPValue(dec)
				if err != nil {
					return nil, err
				}
				j.Arr = append(j.Arr, child)
			}
			if _, err := dec.Token(); err != nil {
				return nil, err
			}
			return j, nil
		}
		return nil, errors.New("unexpected delimiter")
	case string:
		return &mcpJSON{Kind: mcpJSONString, Str: t}, nil
	case bool:
		return &mcpJSON{Kind: mcpJSONBool, Bool: t}, nil
	case json.Number:
		return &mcpJSON{Kind: mcpJSONNumber, Num: string(t)}, nil
	case nil:
		return &mcpJSON{Kind: mcpJSONNull}, nil
	}
	return nil, errors.New("unexpected JSON token")
}

func parseMCPJSON(text string) (*mcpJSON, bool) {
	dec := json.NewDecoder(strings.NewReader(text))
	dec.UseNumber()
	v, err := parseMCPValue(dec)
	if err != nil {
		return nil, false
	}
	if _, err := dec.Token(); err != io.EOF {
		return nil, false
	}
	return v, true
}

func mcpEscapeInto(out *strings.Builder, s string) {
	const hex = "0123456789abcdef"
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
				out.WriteString(`\u00`)
				out.WriteByte(hex[c>>4])
				out.WriteByte(hex[c&15])
			} else {
				out.WriteByte(c)
			}
		}
	}
	out.WriteByte('"')
}

func serializeMCPJSON(v *mcpJSON) string {
	if v == nil {
		return "null"
	}
	var out strings.Builder
	serializeMCPInto(&out, v)
	return out.String()
}

func serializeMCPInto(out *strings.Builder, v *mcpJSON) {
	switch v.Kind {
	case mcpJSONNull:
		out.WriteString("null")
	case mcpJSONBool:
		if v.Bool {
			out.WriteString("true")
		} else {
			out.WriteString("false")
		}
	case mcpJSONNumber:
		out.WriteString(v.Num)
	case mcpJSONString:
		mcpEscapeInto(out, v.Str)
	case mcpJSONArray:
		out.WriteByte('[')
		for i, item := range v.Arr {
			if i > 0 {
				out.WriteByte(',')
			}
			serializeMCPInto(out, item)
		}
		out.WriteByte(']')
	case mcpJSONObject:
		out.WriteByte('{')
		for i, key := range v.Keys {
			if i > 0 {
				out.WriteByte(',')
			}
			mcpEscapeInto(out, key)
			out.WriteByte(':')
			serializeMCPInto(out, v.Vals[key])
		}
		out.WriteByte('}')
	}
}

// ---- JSON-RPC 2.0 ----

type mcpMessageKind int

const (
	mcpMsgInvalid mcpMessageKind = iota
	mcpMsgResponse
	mcpMsgFailure
	mcpMsgNotification
	mcpMsgRequest
)

type mcpMessage struct {
	Kind   mcpMessageKind
	ID     int
	IDJson string // raw JSON of the id, so a server request's id can be echoed verbatim
	Method string
	Params *mcpJSON
	Result *mcpJSON
	Error  string
}

func mcpRequestJSON(id int, method, paramsJSON string, newlineTerminated bool) string {
	var out strings.Builder
	fmt.Fprintf(&out, `{"jsonrpc":"2.0","id":%d,"method":`, id)
	mcpEscapeInto(&out, method)
	if paramsJSON != "" {
		out.WriteString(`,"params":`)
		out.WriteString(paramsJSON)
	}
	out.WriteByte('}')
	if newlineTerminated {
		out.WriteByte('\n')
	}
	return out.String()
}

func mcpNotificationJSON(method, paramsJSON string, newlineTerminated bool) string {
	var out strings.Builder
	out.WriteString(`{"jsonrpc":"2.0","method":`)
	mcpEscapeInto(&out, method)
	if paramsJSON != "" {
		out.WriteString(`,"params":`)
		out.WriteString(paramsJSON)
	}
	out.WriteByte('}')
	if newlineTerminated {
		out.WriteByte('\n')
	}
	return out.String()
}

// NanoCast exposes no capabilities, so a server request is always declined the same way.
func mcpDeclineJSON(idJSON string, newlineTerminated bool) string {
	if idJSON == "" {
		idJSON = "null"
	}
	out := `{"jsonrpc":"2.0","id":` + idJSON +
		`,"error":{"code":-32601,"message":"NanoCast exposes no MCP capabilities."}}`
	if newlineTerminated {
		out += "\n"
	}
	return out
}

func parseMCPMessage(text string) mcpMessage {
	var msg mcpMessage
	root, ok := parseMCPJSON(text)
	if !ok || root.Kind != mcpJSONObject {
		return msg
	}
	id := root.get("id")
	method := root.get("method")
	if method != nil && method.Kind == mcpJSONString {
		if id == nil || id.Kind == mcpJSONNull {
			msg.Kind = mcpMsgNotification
			msg.Method = method.Str
			if params := root.get("params"); params != nil {
				msg.Params = params
			}
			return msg
		}
		msg.Kind = mcpMsgRequest
		msg.Method = method.Str
		msg.IDJson = serializeMCPJSON(id)
		if n, ok := id.getInt(); ok {
			msg.ID = int(n)
		}
		if params := root.get("params"); params != nil {
			msg.Params = params
		}
		return msg
	}
	if id == nil || id.Kind != mcpJSONNumber {
		return msg
	}
	n, ok := id.getInt()
	if !ok {
		return msg
	}
	msg.ID = int(n)
	msg.IDJson = serializeMCPJSON(id)
	if errNode := root.get("error"); errNode != nil {
		if errNode.Kind != mcpJSONObject {
			return msg
		}
		msg.Kind = mcpMsgFailure
		if m := errNode.get("message"); m != nil && m.Kind == mcpJSONString {
			msg.Error = m.Str
		} else {
			msg.Error = "The server failed."
		}
		return msg
	}
	if result := root.get("result"); result != nil {
		msg.Kind = mcpMsgResponse
		msg.Result = result
		return msg
	}
	return msg
}

// findMCPResponse finds the response matching id among parsed messages.
func findMCPResponse(messages []mcpMessage, id int) *mcpMessage {
	for i := range messages {
		m := &messages[i]
		if (m.Kind == mcpMsgResponse || m.Kind == mcpMsgFailure) && m.ID == id {
			return m
		}
	}
	return nil
}

// ---- SSE ----

type mcpSSEParser struct {
	buffer string
}

func (p *mcpSSEParser) feed(data string) []string {
	p.buffer += data
	var out []string
	for {
		lf := strings.Index(p.buffer, "\n\n")
		crlf := strings.Index(p.buffer, "\r\n\r\n")
		at, end := -1, 0
		if lf >= 0 && (crlf < 0 || lf < crlf) {
			at, end = lf, lf+2
		} else if crlf >= 0 {
			at, end = crlf, crlf+4
		}
		if at < 0 {
			break
		}
		frame := p.buffer[:at]
		p.buffer = p.buffer[end:]
		if payload, ok := mcpParseSSEFrame(frame); ok {
			out = append(out, payload)
		}
	}
	return out
}

func (p *mcpSSEParser) finish() []string {
	var out []string
	if p.buffer == "" {
		return out
	}
	frame := p.buffer
	p.buffer = ""
	if payload, ok := mcpParseSSEFrame(frame); ok {
		out = append(out, payload)
	}
	return out
}

func mcpParseSSEFrame(frame string) (string, bool) {
	text := strings.ReplaceAll(frame, "\r\n", "\n")
	var dataLines []string
	start := 0
	for {
		nl := strings.IndexByte(text[start:], '\n')
		var line string
		if nl < 0 {
			line = text[start:]
		} else {
			line = text[start : start+nl]
		}
		if line != "" && line[0] != ':' {
			if line == "data" {
				dataLines = append(dataLines, "")
			} else if strings.HasPrefix(line, "data:") {
				value := line[5:]
				if strings.HasPrefix(value, " ") {
					value = value[1:]
				}
				dataLines = append(dataLines, value)
			}
		}
		if nl < 0 {
			break
		}
		start += nl + 1
	}
	if len(dataLines) == 0 {
		return "", false
	}
	return strings.Join(dataLines, "\n"), true
}

func isMCPEventStream(contentType string) bool {
	return strings.HasPrefix(strings.ToLower(strings.TrimSpace(contentType)), "text/event-stream")
}

// messagesFromHTTP decodes a JSON body as one message or an SSE body as every
// data frame it carried.
func mcpMessagesFromHTTP(body, contentType string) []mcpMessage {
	var out []mcpMessage
	if !isMCPEventStream(contentType) {
		out = append(out, parseMCPMessage(body))
		return out
	}
	var parser mcpSSEParser
	for _, frame := range parser.feed(body) {
		out = append(out, parseMCPMessage(frame))
	}
	for _, frame := range parser.finish() {
		out = append(out, parseMCPMessage(frame))
	}
	return out
}

// ---- tools ----

type mcpTool struct {
	Name        string
	Description string
	InputSchema string
}

func parseMCPTools(result *mcpJSON) []mcpTool {
	var out []mcpTool
	if result == nil || result.Kind != mcpJSONObject {
		return out
	}
	tools := result.get("tools")
	if tools == nil || tools.Kind != mcpJSONArray {
		return out
	}
	for _, entry := range tools.Arr {
		if entry == nil || entry.Kind != mcpJSONObject {
			continue
		}
		name := entry.get("name")
		if name == nil || name.Kind != mcpJSONString || name.Str == "" {
			continue
		}
		tool := mcpTool{Name: name.Str, InputSchema: `{"type":"object"}`}
		if desc := entry.get("description"); desc != nil && desc.Kind == mcpJSONString {
			tool.Description = desc.Str
		}
		if schema := entry.get("inputSchema"); schema != nil {
			tool.InputSchema = serializeMCPJSON(schema)
		}
		out = append(out, tool)
	}
	return out
}

type mcpToolOutput struct {
	Content string
	IsError bool
}

func flattenMCPToolResult(result *mcpJSON) mcpToolOutput {
	var out mcpToolOutput
	if result == nil || result.Kind != mcpJSONObject {
		out.Content = "The tool returned no content."
		return out
	}
	if errNode := result.get("isError"); errNode != nil && errNode.Kind == mcpJSONBool {
		out.IsError = errNode.Bool
	}
	var blocks []string
	if content := result.get("content"); content != nil && content.Kind == mcpJSONArray {
		for _, block := range content.Arr {
			if block == nil || block.Kind != mcpJSONObject {
				continue
			}
			typ := block.get("type")
			if typ == nil || typ.Kind != mcpJSONString {
				continue
			}
			switch typ.Str {
			case "text":
				if text := block.get("text"); text != nil && text.Kind == mcpJSONString {
					blocks = append(blocks, text.Str)
				}
			case "resource":
				resource := block.get("resource")
				if resource == nil || resource.Kind != mcpJSONObject {
					continue
				}
				if text := resource.get("text"); text != nil && text.Kind == mcpJSONString {
					blocks = append(blocks, text.Str)
				} else if uri := resource.get("uri"); uri != nil && uri.Kind == mcpJSONString {
					blocks = append(blocks, "[resource "+uri.Str+"]")
				}
			case "resource_link":
				if uri := block.get("uri"); uri != nil && uri.Kind == mcpJSONString {
					blocks = append(blocks, "[resource "+uri.Str+"]")
				}
			case "image", "audio":
				blocks = append(blocks, "["+typ.Str+" content omitted]")
			}
		}
	}
	if len(blocks) > 0 {
		out.Content = strings.Join(blocks, "\n")
		return out
	}
	if structured := result.get("structuredContent"); structured != nil {
		out.Content = serializeMCPJSON(structured)
		return out
	}
	out.Content = "The tool returned no content."
	return out
}

// ---- configuration ----

type mcpTransport int

const (
	mcpTransportStdio mcpTransport = iota
	mcpTransportHTTP
)

type mcpServer struct {
	Name      string
	Slug      string
	Enabled   bool
	Transport mcpTransport
	// stdio
	Command string
	Args    []string
	Env     [][2]string
	// http
	URL         string
	HeaderName  string
	HeaderValue string
}

func (s mcpServer) Summary() string {
	if s.Transport == mcpTransportHTTP {
		return s.URL
	}
	out := s.Command
	for _, arg := range s.Args {
		out += " " + arg
	}
	return out
}

func normalizeMCPSlug(name string) string {
	const maxLength = 24
	var slug []byte
	pendingSeparator := false
	for i := 0; i < len(name); i++ {
		c := name[i]
		if c >= 'A' && c <= 'Z' {
			c = c - 'A' + 'a'
		}
		if (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') {
			if pendingSeparator && len(slug) > 0 {
				slug = append(slug, '-')
			}
			pendingSeparator = false
			slug = append(slug, c)
		} else {
			pendingSeparator = true
		}
		if len(slug) > maxLength {
			slug = slug[:maxLength]
		}
		if len(slug) >= maxLength {
			break
		}
	}
	if len(slug) == 0 {
		return "server"
	}
	return string(slug)
}

func makeMCPSlug(name string, existing map[string]bool) string {
	base := normalizeMCPSlug(name)
	if !existing[base] {
		return base
	}
	for suffix := 2; suffix <= 99; suffix++ {
		tail := "-" + strconv.Itoa(suffix)
		prefix := base
		if len(prefix)+len(tail) > 24 {
			prefix = prefix[:24-len(tail)]
		}
		candidate := prefix + tail
		if !existing[candidate] {
			return candidate
		}
	}
	return base
}

func mcpSettingEnabled(value string) bool {
	v := strings.ToLower(strings.TrimSpace(value))
	return v == "1" || v == "on" || v == "true" || v == "yes"
}

func mcpKeyEnabledInSection(section []string, wanted string) bool {
	for _, raw := range section {
		for _, entry := range strings.Split(raw, "\x00") {
			line := strings.TrimSpace(entry)
			if line == "" || line[0] == ';' || line[0] == '#' {
				continue
			}
			eq := strings.IndexByte(line, '=')
			if eq < 0 || !strings.EqualFold(strings.TrimSpace(line[:eq]), wanted) {
				continue
			}
			return mcpSettingEnabled(strings.TrimSpace(line[eq+1:]))
		}
	}
	return false
}

func mcpEnabledFromSection(section []string) bool {
	return mcpKeyEnabledInSection(section, "enabled")
}

// mcpEnabledSetting reads [MCP] enabled from the settings.go cache.
func mcpEnabledSetting() bool {
	return mcpSettingEnabled(settingString("MCP", "enabled", ""))
}

// toolsSettingKey is the per-server opt-in for offering a server's tools to AI
// chat: [MCP] tools.<slug>=1 (off by default).
func mcptoolsSettingKey(slug string) string {
	return "tools." + slug
}

func mcpServerToolsEnabled(section []string, slug string) bool {
	return mcpKeyEnabledInSection(section, mcptoolsSettingKey(slug))
}

func mcpFieldString(obj *mcpJSON, key, fallback string) string {
	if v := obj.get(key); v != nil && v.Kind == mcpJSONString {
		return v.Str
	}
	if fallback != "" {
		if v := obj.get(fallback); v != nil && v.Kind == mcpJSONString {
			return v.Str
		}
	}
	return ""
}

func mcpFieldBool(obj *mcpJSON, key string, fallback bool) bool {
	if v := obj.get(key); v != nil && v.Kind == mcpJSONBool {
		return v.Bool
	}
	return fallback
}

func mcpReadEnv(obj *mcpJSON, out *mcpServer) {
	env := obj.get("env")
	if env == nil || env.Kind != mcpJSONObject {
		return
	}
	for _, key := range env.Keys {
		if v := env.Vals[key]; v != nil && v.Kind == mcpJSONString {
			out.Env = append(out.Env, [2]string{key, v.Str})
		}
	}
}

func mcpReadArgs(obj *mcpJSON, key, fallback string, out *mcpServer) {
	args := obj.get(key)
	if args == nil && fallback != "" {
		args = obj.get(fallback)
	}
	if args != nil && args.Kind == mcpJSONArray {
		for _, item := range args.Arr {
			if item != nil && item.Kind == mcpJSONString {
				out.Args = append(out.Args, item.Str)
			}
		}
	}
}

func mcpParseStdioFields(obj *mcpJSON, out *mcpServer) bool {
	out.Transport = mcpTransportStdio
	out.Command = mcpFieldString(obj, "command", "_0")
	mcpReadArgs(obj, "args", "_1", out)
	mcpReadArgs(obj, "arguments", "", out)
	mcpReadEnv(obj, out)
	return strings.TrimSpace(out.Command) != ""
}

func mcpParseHTTPFields(obj *mcpJSON, out *mcpServer) bool {
	out.Transport = mcpTransportHTTP
	out.URL = mcpFieldString(obj, "url", "_0")
	if out.URL == "" {
		return false
	}
	out.HeaderName = mcpFieldString(obj, "headerName", "")
	if out.HeaderName == "" {
		out.HeaderName = "Authorization"
	}
	out.HeaderValue = mcpFieldString(obj, "headerValue", "")
	if out.HeaderValue == "" {
		headers := obj.get("headers")
		if headers != nil && headers.Kind == mcpJSONObject && len(headers.Keys) > 0 {
			if auth := headers.get("Authorization"); auth != nil {
				out.HeaderName = "Authorization"
				if auth.Kind == mcpJSONString {
					out.HeaderValue = auth.Str
				}
			} else {
				chosen := headers.Keys[0]
				if v := headers.Vals[chosen]; v != nil && v.Kind == mcpJSONString {
					out.HeaderName = chosen
					out.HeaderValue = v.Str
				}
			}
		}
	}
	return true
}

func mcpParseClaudeServer(obj *mcpJSON, out *mcpServer) bool {
	if obj == nil || obj.Kind != mcpJSONObject {
		return false
	}
	hasCommand, hasURL := false, false
	if c := obj.get("command"); c != nil && c.Kind == mcpJSONString && strings.TrimSpace(c.Str) != "" {
		hasCommand = true
	}
	if u := obj.get("url"); u != nil && u.Kind == mcpJSONString && strings.TrimSpace(u.Str) != "" {
		hasURL = true
	}
	if hasCommand {
		if !mcpParseStdioFields(obj, out) {
			return false
		}
	} else if hasURL {
		if !mcpParseHTTPFields(obj, out) {
			return false
		}
	} else {
		return false
	}
	out.Enabled = mcpFieldBool(obj, "enabled", true)
	if mcpFieldBool(obj, "disabled", false) {
		out.Enabled = false
	}
	return true
}

func mcpParseUpstreamServer(obj *mcpJSON, out *mcpServer) bool {
	if obj == nil || obj.Kind != mcpJSONObject {
		return false
	}
	transport := obj.get("transport")
	if transport == nil || transport.Kind != mcpJSONObject {
		return false
	}
	if stdio := transport.get("stdio"); stdio != nil {
		if stdio.Kind != mcpJSONObject || !mcpParseStdioFields(stdio, out) {
			return false
		}
	} else if httpNode := transport.get("http"); httpNode != nil {
		if httpNode.Kind != mcpJSONObject || !mcpParseHTTPFields(httpNode, out) {
			return false
		}
	} else {
		return false
	}
	out.Enabled = mcpFieldBool(obj, "isEnabled", mcpFieldBool(obj, "enabled", true))
	if mcpFieldBool(obj, "disabled", false) {
		out.Enabled = false
	}
	return true
}

func parseMCPConfig(text string) []mcpServer {
	var servers []mcpServer
	root, ok := parseMCPJSON(text)
	if !ok {
		return servers
	}
	slugs := map[string]bool{}
	add := func(server mcpServer, explicitSlug string) {
		server.Name = strings.TrimSpace(server.Name)
		if server.Name == "" {
			return
		}
		wanted := explicitSlug
		if wanted == "" {
			wanted = server.Name
		}
		server.Slug = makeMCPSlug(wanted, slugs)
		slugs[server.Slug] = true
		servers = append(servers, server)
	}
	if root.Kind == mcpJSONArray {
		for _, item := range root.Arr {
			var server mcpServer
			if !mcpParseUpstreamServer(item, &server) {
				continue
			}
			server.Name = mcpFieldString(item, "name", "")
			if server.Name == "" {
				server.Name = mcpFieldString(item, "slug", "")
			}
			slug := mcpFieldString(item, "slug", "")
			add(server, slug)
		}
		return servers
	}
	if root.Kind != mcpJSONObject {
		return servers
	}
	mapping := root.get("mcpServers")
	if mapping == nil || mapping.Kind != mcpJSONObject {
		return servers
	}
	for _, name := range mapping.Keys {
		entry := mapping.Vals[name]
		var server mcpServer
		if !mcpParseClaudeServer(entry, &server) {
			continue
		}
		server.Name = name
		add(server, name)
	}
	return servers
}

func mcpLoadConfigFile(path string) []mcpServer {
	file, err := readBoundedFile(path, mcpMaxConfigBytes)
	if err != nil {
		return nil
	}
	text := string(file)
	if strings.HasPrefix(text, "\xef\xbb\xbf") {
		text = text[3:]
	}
	return parseMCPConfig(text)
}

func mcpConfigPath(configDir string) string {
	if configDir == "" {
		return ""
	}
	return filepath.Join(configDir, "mcp.json")
}

func mcpLoadServers(configDir string) []mcpServer {
	path := mcpConfigPath(configDir)
	if path == "" {
		return nil
	}
	return mcpLoadConfigFile(path)
}

// ---- transports ----

func mcpQuoteArg(arg string) string {
	needsQuote := arg == ""
	for _, c := range arg {
		if c == ' ' || c == '\t' || c == '"' {
			needsQuote = true
			break
		}
	}
	if !needsQuote {
		return arg
	}
	var out strings.Builder
	out.WriteByte('"')
	backslashes := 0
	for _, c := range arg {
		if c == '\\' {
			backslashes++
		} else if c == '"' {
			out.WriteString(strings.Repeat(`\`, backslashes*2+1))
			out.WriteByte('"')
			backslashes = 0
		} else {
			out.WriteString(strings.Repeat(`\`, backslashes))
			backslashes = 0
			out.WriteRune(c)
		}
	}
	out.WriteString(strings.Repeat(`\`, backslashes*2))
	out.WriteByte('"')
	return out.String()
}

func mcpHeaderSafe(text string) string {
	return strings.NewReplacer("\r", "", "\n", "").Replace(text)
}

func mcpEnvForCommand(extra [][2]string) []string {
	env := os.Environ()
	if len(extra) == 0 {
		return env
	}
	windows := runtime.GOOS == "windows"
	for _, kv := range extra {
		key := kv[0]
		replaced := false
		for i, entry := range env {
			eq := strings.IndexByte(entry, '=')
			if eq < 0 {
				continue
			}
			same := entry[:eq] == key
			if windows {
				same = strings.EqualFold(entry[:eq], key)
			}
			if same {
				env[i] = key + "=" + kv[1]
				replaced = true
				break
			}
		}
		if !replaced {
			env = append(env, key+"="+kv[1])
		}
	}
	return env
}

var mcpHTTPClient = &http.Client{
	Transport: &http.Transport{
		Proxy: http.ProxyFromEnvironment,
		DialContext: (&net.Dialer{
			Timeout: 10 * time.Second,
		}).DialContext,
		TLSHandshakeTimeout: 10 * time.Second,
	},
}

// mcpClient is one server connection: handshake on connect, then tools/list
// and tools/call on demand. Blocking; not thread-safe; Manager or the chat
// tool session serializes use.
type mcpClient struct {
	server    mcpServer
	connected bool
	nextID    int
	sessionID string

	// stdio state
	cmd       *exec.Cmd
	job       uintptr
	stdin     io.WriteCloser
	lines     chan string
	stdioDone chan struct{}
	waitDone  chan struct{}
	outR      *os.File
	errR      *os.File
	mu        sync.Mutex
	stderrBuf []byte
	fatalErr  string
	exitCode  int
	exited    bool
}

func newMCPClient(server mcpServer) *mcpClient {
	return &mcpClient{server: server, nextID: 1}
}

func (c *mcpClient) connect() error {
	if c.connected {
		return nil
	}
	c.nextID = 1
	c.sessionID = ""
	if c.server.Transport == mcpTransportHTTP {
		url := strings.TrimSpace(c.server.URL)
		if len(url) >= 4096 || !(strings.HasPrefix(url, "http://") || strings.HasPrefix(url, "https://")) {
			return errors.New("The server address is not valid.")
		}
		c.connected = true
	} else {
		if err := c.startStdio(); err != nil {
			return err
		}
		c.connected = true
	}
	handshake := `{"protocolVersion":"` + mcpProtocolVersion +
		`","capabilities":{},"clientInfo":{"name":"nanocast","version":"` + mcpClientVersion + `"}}`
	if _, err := c.request("initialize", handshake, 15*time.Second); err != nil {
		c.disconnect()
		return err
	}
	if !c.notify("notifications/initialized") {
		c.disconnect()
		return errors.New("The server could not be reached.")
	}
	return nil
}

func (c *mcpClient) listTools() ([]mcpTool, error) {
	result, err := c.request("tools/list", "", 15*time.Second)
	if err != nil {
		return nil, err
	}
	return parseMCPTools(result), nil
}

func (c *mcpClient) callTool(name, argsJSON string) (mcpToolOutput, error) {
	args := "{}"
	if argsJSON != "" {
		if parsed, ok := parseMCPJSON(argsJSON); ok && parsed.Kind == mcpJSONObject {
			args = serializeMCPJSON(parsed)
		}
	}
	var params strings.Builder
	params.WriteString(`{"name":`)
	mcpEscapeInto(&params, name)
	params.WriteString(`,"arguments":`)
	params.WriteString(args)
	params.WriteByte('}')
	result, err := c.request("tools/call", params.String(), 60*time.Second)
	if err != nil {
		return mcpToolOutput{}, err
	}
	return flattenMCPToolResult(result), nil
}

func (c *mcpClient) request(method, paramsJSON string, timeout time.Duration) (*mcpJSON, error) {
	if !c.connected {
		return nil, errors.New("The server is not running.")
	}
	id := c.nextID
	c.nextID++
	body := mcpRequestJSON(id, method, paramsJSON, false)
	if c.server.Transport == mcpTransportHTTP {
		return c.requestHTTP(id, body, timeout)
	}
	return c.requestStdio(id, body, timeout)
}

func (c *mcpClient) notify(method string) bool {
	if !c.connected {
		return false
	}
	body := mcpNotificationJSON(method, "", false)
	if c.server.Transport == mcpTransportHTTP {
		_, _, status, err := c.httpPost(body, 15*time.Second)
		return err == nil && status >= 200 && status < 300
	}
	if c.stdin == nil {
		return false
	}
	_, err := io.WriteString(c.stdin, body+"\n")
	return err == nil
}

func (c *mcpClient) startStdio() error {
	if strings.TrimSpace(c.server.Command) == "" {
		return errors.New("Could not start the MCP server.")
	}
	cmd := exec.Command(c.server.Command, c.server.Args...)
	cmd.Env = mcpEnvForCommand(c.server.Env)
	if attr := mcpHideWindowAttr(); attr != nil {
		cmd.SysProcAttr = attr
	}
	inR, inW, err := os.Pipe()
	if err != nil {
		return errors.New("Could not start the MCP server.")
	}
	outR, outW, err := os.Pipe()
	if err != nil {
		_ = inR.Close()
		_ = inW.Close()
		return errors.New("Could not start the MCP server.")
	}
	errR, errW, err := os.Pipe()
	if err != nil {
		_ = inR.Close()
		_ = inW.Close()
		_ = outR.Close()
		_ = outW.Close()
		return errors.New("Could not start the MCP server.")
	}
	cmd.Stdin = inR
	cmd.Stdout = outW
	cmd.Stderr = errW
	startErr := cmd.Start()
	_ = inR.Close()
	_ = outW.Close()
	_ = errW.Close()
	if startErr != nil {
		_ = inW.Close()
		_ = outR.Close()
		_ = errR.Close()
		return fmt.Errorf("Could not start %q.", c.server.Command)
	}
	c.cmd = cmd
	c.job = mcpAttachJob(cmd.Process.Pid)
	c.stdin = inW
	c.outR = outR
	c.errR = errR
	c.lines = make(chan string, 64)
	c.stdioDone = make(chan struct{})
	c.waitDone = make(chan struct{})
	c.mu.Lock()
	c.stderrBuf = nil
	c.fatalErr = ""
	c.exitCode = 0
	c.exited = false
	c.mu.Unlock()

	// The goroutines use these channels, not c's fields: disconnect clears
	// the fields as soon as waitDone closes.
	lines, done, waitDone := c.lines, c.stdioDone, c.waitDone
	go func() {
		defer close(lines)
		reader := bufio.NewReaderSize(outR, 64*1024)
		for {
			line, err := reader.ReadString('\n')
			if len(line) > 0 {
				if len(line) > mcpOutputLimit {
					c.mu.Lock()
					c.fatalErr = "The server sent an unterminated oversized response and was disconnected."
					c.mu.Unlock()
					return
				}
				text := strings.TrimRight(line, "\r\n")
				if text != "" {
					select {
					case lines <- text:
					case <-done:
						return
					}
				}
			}
			if err != nil {
				return
			}
		}
	}()
	go func() {
		defer errR.Close()
		buf := make([]byte, 4096)
		for {
			n, err := errR.Read(buf)
			if n > 0 {
				c.mu.Lock()
				c.stderrBuf = append(c.stderrBuf, buf[:n]...)
				if len(c.stderrBuf) > 8192 {
					c.stderrBuf = append([]byte(nil), c.stderrBuf[len(c.stderrBuf)-8192:]...)
				}
				c.mu.Unlock()
			}
			if err != nil {
				return
			}
		}
	}()
	go func() {
		err := cmd.Wait()
		code := 0
		var exitErr *exec.ExitError
		if errors.As(err, &exitErr) {
			code = exitErr.ExitCode()
		}
		c.mu.Lock()
		c.exitCode = code
		c.exited = true
		c.mu.Unlock()
		close(done)
		close(waitDone)
	}()
	return nil
}

func (c *mcpClient) exitedMessage() string {
	c.mu.Lock()
	stderr := strings.TrimSpace(string(c.stderrBuf))
	exited, code := c.exited, c.exitCode
	c.mu.Unlock()
	if stderr != "" {
		return stderr
	}
	if exited {
		return fmt.Sprintf("The server exited with status %d.", code)
	}
	return "The server exited with status 0."
}

func (c *mcpClient) requestStdio(wantID int, body string, timeout time.Duration) (*mcpJSON, error) {
	if c.stdin == nil {
		return nil, errors.New("The server is not running.")
	}
	if _, err := io.WriteString(c.stdin, body+"\n"); err != nil {
		return nil, errors.New(c.exitedMessage())
	}
	timer := time.NewTimer(timeout)
	defer timer.Stop()
	for {
		select {
		case line, ok := <-c.lines:
			if !ok {
				c.mu.Lock()
				fatal := c.fatalErr
				c.mu.Unlock()
				if fatal != "" {
					return nil, errors.New(fatal)
				}
				return nil, errors.New(c.exitedMessage())
			}
			if line == "" {
				continue
			}
			msg := parseMCPMessage(line)
			if msg.Kind == mcpMsgRequest {
				_, _ = io.WriteString(c.stdin, mcpDeclineJSON(msg.IDJson, true))
			} else if (msg.Kind == mcpMsgResponse || msg.Kind == mcpMsgFailure) && msg.ID == wantID {
				if msg.Kind == mcpMsgFailure {
					return nil, errors.New(msg.Error)
				}
				return msg.Result, nil
			}
		case <-timer.C:
			return nil, errors.New("The server did not respond in time.")
		}
	}
}

func (c *mcpClient) httpPost(body string, timeout time.Duration) (string, string, int, error) {
	rawURL := strings.TrimSpace(c.server.URL)
	if len(rawURL) >= 4096 || !(strings.HasPrefix(rawURL, "http://") || strings.HasPrefix(rawURL, "https://")) {
		return "", "", 0, errors.New("The server address is not valid.")
	}
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	req, err := http.NewRequestWithContext(ctx, http.MethodPost, rawURL, strings.NewReader(body))
	if err != nil {
		return "", "", 0, errors.New("The server address is not valid.")
	}
	req.Header.Set("Content-Type", "application/json")
	req.Header.Set("Accept", "application/json, text/event-stream")
	req.Header.Set("MCP-Protocol-Version", mcpProtocolVersion)
	req.Header.Set("User-Agent", aiUserAgent)
	if c.sessionID != "" {
		req.Header.Set("Mcp-Session-Id", mcpHeaderSafe(c.sessionID))
	}
	headerName := mcpHeaderSafe(c.server.HeaderName)
	headerValue := mcpHeaderSafe(c.server.HeaderValue)
	if headerName != "" && headerValue != "" {
		req.Header.Set(headerName, headerValue)
	}
	resp, err := mcpHTTPClient.Do(req)
	if err != nil {
		if errors.Is(err, context.DeadlineExceeded) {
			return "", "", 0, errors.New("The server took too long to respond.")
		}
		var ne net.Error
		if errors.As(err, &ne) && ne.Timeout() {
			return "", "", 0, errors.New("The server took too long to respond.")
		}
		return "", "", 0, errors.New("The server could not be reached.")
	}
	defer resp.Body.Close()
	if sid := strings.TrimSpace(resp.Header.Get("Mcp-Session-Id")); sid != "" {
		c.sessionID = sid
	}
	contentType := resp.Header.Get("Content-Type")
	bodyBytes, err := io.ReadAll(io.LimitReader(resp.Body, mcpOutputLimit+1))
	if err != nil {
		if errors.Is(err, context.DeadlineExceeded) {
			return "", "", 0, errors.New("The server took too long to respond.")
		}
		return "", "", 0, errors.New("The request to the server failed.")
	}
	if len(bodyBytes) > mcpOutputLimit {
		return "", "", 0, errors.New("The server sent an oversized response.")
	}
	status := resp.StatusCode
	if status == 401 || status == 403 {
		return "", "", status, errors.New("The server rejected NanoCast's credentials.")
	}
	if status == 404 && c.sessionID != "" {
		c.sessionID = ""
		return "", "", status, errors.New("The server ended the session.")
	}
	if status < 200 || status >= 300 {
		return "", "", status, fmt.Errorf("The server answered HTTP %d.", status)
	}
	return string(bodyBytes), contentType, status, nil
}

func (c *mcpClient) requestHTTP(wantID int, body string, timeout time.Duration) (*mcpJSON, error) {
	responseBody, contentType, _, err := c.httpPost(body, timeout)
	if err != nil {
		return nil, err
	}
	messages := mcpMessagesFromHTTP(responseBody, contentType)
	match := findMCPResponse(messages, wantID)
	if match == nil {
		return nil, errors.New("The server sent a response NanoCast could not read.")
	}
	if match.Kind == mcpMsgFailure {
		return nil, errors.New(match.Error)
	}
	return match.Result, nil
}

func (c *mcpClient) disconnect() {
	if c.stdin != nil {
		_ = c.stdin.Close()
		c.stdin = nil
	}
	if c.cmd != nil && c.cmd.Process != nil {
		if c.waitDone != nil {
			select {
			case <-c.waitDone:
			case <-time.After(300 * time.Millisecond):
				_ = c.cmd.Process.Kill()
				<-c.waitDone
			}
		} else {
			_ = c.cmd.Process.Kill()
		}
	}
	c.cmd = nil
	if c.job != 0 {
		mcpCloseJob(c.job)
		c.job = 0
	}
	if c.outR != nil {
		_ = c.outR.Close()
		c.outR = nil
	}
	if c.errR != nil {
		_ = c.errR.Close()
		c.errR = nil
	}
	c.lines = nil
	c.stdioDone = nil
	c.waitDone = nil
	c.sessionID = ""
	c.connected = false
	c.nextID = 1
}

// mcpManager holds one connection per server, started only when asked.
type mcpManager struct {
	servers []mcpServer
	clients map[int]*mcpClient
}

func newMCPManager(servers []mcpServer) *mcpManager {
	return &mcpManager{servers: servers, clients: map[int]*mcpClient{}}
}

func (m *mcpManager) connect(index int) error {
	if index < 0 || index >= len(m.servers) {
		return errors.New("The server is not configured.")
	}
	if client := m.clients[index]; client != nil && client.connected {
		return nil
	}
	client := newMCPClient(m.servers[index])
	if err := client.connect(); err != nil {
		return err
	}
	m.clients[index] = client
	return nil
}

func (m *mcpManager) connected(index int) bool {
	client := m.clients[index]
	return client != nil && client.connected
}

func (m *mcpManager) listTools(index int) ([]mcpTool, error) {
	client := m.clients[index]
	if client == nil || !client.connected {
		return nil, errors.New("The server is not running.")
	}
	return client.listTools()
}

func (m *mcpManager) callTool(index int, name, argsJSON string) (mcpToolOutput, error) {
	client := m.clients[index]
	if client == nil || !client.connected {
		return mcpToolOutput{}, errors.New("The server is not running.")
	}
	return client.callTool(name, argsJSON)
}

func (m *mcpManager) disconnectAll() {
	indices := make([]int, 0, len(m.clients))
	for i := range m.clients {
		indices = append(indices, i)
	}
	sort.Ints(indices)
	for _, i := range indices {
		m.clients[i].disconnect()
	}
	m.clients = map[int]*mcpClient{}
}
