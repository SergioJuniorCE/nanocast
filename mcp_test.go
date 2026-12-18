package main

import (
	"bufio"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"strings"
	"sync"
	"testing"
	"time"
)

func TestMCPJSONAndFraming(t *testing.T) {
	parsed, ok := parseMCPJSON("{\"a\":1,\"b\":\"x\\n\\u00e9\\ud83d\\ude00\",\"c\":[true,null,-2.5e3],\"d\":{\"k\":\"v\"}}")
	if !ok || parsed.Kind != mcpJSONObject {
		t.Fatal("parse failed")
	}
	if parsed.get("a") == nil || parsed.get("a").Num != "1" {
		t.Errorf("a = %#v", parsed.get("a"))
	}
	if got := parsed.get("b").Str; got != "x\né😀" {
		t.Errorf("b = %q", got)
	}
	arr := parsed.get("c").Arr
	if len(arr) != 3 || arr[2].Num != "-2.5e3" {
		t.Errorf("c = %#v", arr)
	}
	serialized := serializeMCPJSON(parsed)
	reparsed, ok := parseMCPJSON(serialized)
	if !ok || serializeMCPJSON(reparsed) != serialized {
		t.Errorf("round trip failed: %s", serialized)
	}
	if _, ok := parseMCPJSON("{"); ok {
		t.Error("truncated JSON parsed")
	}
	if _, ok := parseMCPJSON("{} trailing"); ok {
		t.Error("trailing JSON parsed")
	}

	if got, want := mcpRequestJSON(1, "initialize", `{"capabilities":{}}`, false),
		`{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}}`; got != want {
		t.Errorf("requestJson = %q, want %q", got, want)
	}
	if got, want := mcpRequestJSON(2, "tools/list", "", true),
		"{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n"; got != want {
		t.Errorf("requestJson newline = %q", got)
	}
	if got, want := mcpNotificationJSON("notifications/initialized", "", true),
		"{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"; got != want {
		t.Errorf("notificationJson = %q", got)
	}
	if got, want := mcpNotificationJSON("x", "{}", false),
		`{"jsonrpc":"2.0","method":"x","params":{}}`; got != want {
		t.Errorf("notificationJson params = %q", got)
	}
	if got, want := mcpDeclineJSON("7", true),
		"{\"jsonrpc\":\"2.0\",\"id\":7,\"error\":{\"code\":-32601,\"message\":\"NanoCast exposes no MCP capabilities.\"}}\n"; got != want {
		t.Errorf("declineJson = %q", got)
	}
	if got, want := mcpRequestJSON(1, `a"b`, "", false),
		`{"jsonrpc":"2.0","id":1,"method":"a\"b"}`; got != want {
		t.Errorf("escaped method = %q", got)
	}
}

func TestMCPMessageParsing(t *testing.T) {
	resp := parseMCPMessage(`{"jsonrpc":"2.0","id":42,"result":{"tools":[]}}`)
	if resp.Kind != mcpMsgResponse || resp.ID != 42 || resp.Result.get("tools") == nil {
		t.Errorf("resp = %#v", resp)
	}
	fail := parseMCPMessage(`{"jsonrpc":"2.0","id":3,"error":{"code":-32602,"message":"bad args"}}`)
	if fail.Kind != mcpMsgFailure || fail.ID != 3 || fail.Error != "bad args" {
		t.Errorf("fail = %#v", fail)
	}
	failDefault := parseMCPMessage(`{"jsonrpc":"2.0","id":4,"error":{"code":-1}}`)
	if failDefault.Kind != mcpMsgFailure || failDefault.Error != "The server failed." {
		t.Errorf("failDefault = %#v", failDefault)
	}
	note := parseMCPMessage(`{"jsonrpc":"2.0","method":"notifications/tools/list_changed"}`)
	if note.Kind != mcpMsgNotification || note.Method != "notifications/tools/list_changed" {
		t.Errorf("note = %#v", note)
	}
	req := parseMCPMessage(`{"jsonrpc":"2.0","id":"req-9","method":"roots/list"}`)
	if req.Kind != mcpMsgRequest || req.Method != "roots/list" || req.IDJson != `"req-9"` {
		t.Errorf("req = %#v", req)
	}
	numReq := parseMCPMessage(`{"jsonrpc":"2.0","id":77,"method":"sampling/createMessage"}`)
	if numReq.Kind != mcpMsgRequest || numReq.ID != 77 || numReq.IDJson != "77" {
		t.Errorf("numReq = %#v", numReq)
	}
	if !strings.Contains(mcpDeclineJSON(req.IDJson, false), `"id":"req-9"`) {
		t.Error("decline should echo id verbatim")
	}
	if parseMCPMessage("not json").Kind != mcpMsgInvalid {
		t.Error("invalid json should be invalid")
	}
	if parseMCPMessage(`{"jsonrpc":"2.0","id":"str","result":{}}`).Kind != mcpMsgInvalid {
		t.Error("string response id should be invalid")
	}
	if parseMCPMessage(`{"jsonrpc":"2.0","id":5}`).Kind != mcpMsgInvalid {
		t.Error("empty response should be invalid")
	}
	batch := []mcpMessage{note, fail, resp}
	if findMCPResponse(batch, 42) != &batch[2] || findMCPResponse(batch, 3) != &batch[1] || findMCPResponse(batch, 99) != nil {
		t.Error("findResponse mismatch")
	}
}

func TestMCPSSEAndHTTPMessages(t *testing.T) {
	sse := ": keepalive\r\n" +
		"event: message\r\n" +
		"data: {\"jsonrpc\":\"2.0\",\"id\":1,\r\n" +
		"data: \"result\":{\"ok\":true}}\r\n" +
		"\r\n" +
		"data: second\r\n" +
		"\r\n" +
		"data: tail"
	var parser mcpSSEParser
	var frames []string
	for i := 0; i < len(sse); i++ {
		frames = append(frames, parser.feed(sse[i:i+1])...)
	}
	frames = append(frames, parser.finish()...)
	if len(frames) != 3 {
		t.Fatalf("frames = %#v", frames)
	}
	if frames[0] != "{\"jsonrpc\":\"2.0\",\"id\":1,\n\"result\":{\"ok\":true}}" || frames[1] != "second" || frames[2] != "tail" {
		t.Errorf("frames = %#v", frames)
	}
	if len((&mcpSSEParser{}).finish()) != 0 {
		t.Error("empty parser finish should be empty")
	}
	jsonMsgs := mcpMessagesFromHTTP(`{"jsonrpc":"2.0","id":1,"result":{}}`, "application/json; charset=utf-8")
	if len(jsonMsgs) != 1 || jsonMsgs[0].Kind != mcpMsgResponse || jsonMsgs[0].ID != 1 {
		t.Errorf("json messages = %#v", jsonMsgs)
	}
	sseMsgs := mcpMessagesFromHTTP(
		"data: {\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"v\":2}}\n\n"+
			"data: {\"jsonrpc\":\"2.0\",\"method\":\"note\"}\n\n",
		"text/event-stream; charset=utf-8")
	if len(sseMsgs) != 2 || sseMsgs[0].Kind != mcpMsgResponse || sseMsgs[0].ID != 2 ||
		sseMsgs[1].Kind != mcpMsgNotification || sseMsgs[1].Method != "note" {
		t.Errorf("sse messages = %#v", sseMsgs)
	}
	if !isMCPEventStream(" Text/Event-Stream ; charset=utf-8") || isMCPEventStream("application/json") {
		t.Error("isEventStream cases")
	}
}

func TestMCPToolsAndFlattening(t *testing.T) {
	toolsResult, ok := parseMCPJSON(`{"tools":[
		{"name":"echo","description":"Echo text","inputSchema":{"type":"object","properties":{"text":{"type":"string"}}}},
		{"name":"bare"},
		{"name":""},
		{"description":"no name"},
		"junk"
	]}`)
	if !ok {
		t.Fatal("parse tools failed")
	}
	tools := parseMCPTools(toolsResult)
	if len(tools) != 2 {
		t.Fatalf("tools = %#v", tools)
	}
	if tools[0].Name != "echo" || tools[0].Description != "Echo text" ||
		tools[0].InputSchema != `{"type":"object","properties":{"text":{"type":"string"}}}` {
		t.Errorf("tool 0 = %#v", tools[0])
	}
	if tools[1].Name != "bare" || tools[1].Description != "" || tools[1].InputSchema != `{"type":"object"}` {
		t.Errorf("tool 1 = %#v", tools[1])
	}

	outResult, ok := parseMCPJSON(`{"content":[
		{"type":"text","text":"hello"},
		{"type":"resource","resource":{"text":"res text"}},
		{"type":"resource","resource":{"uri":"file:///a"}},
		{"type":"resource_link","uri":"https://x/y"},
		{"type":"image","data":"abc"},
		{"type":"audio"},
		{"type":"unknown"}
	]}`)
	if !ok {
		t.Fatal("parse output failed")
	}
	flat := flattenMCPToolResult(outResult)
	if flat.IsError || flat.Content != "hello\nres text\n[resource file:///a]\n[resource https://x/y]\n[image content omitted]\n[audio content omitted]" {
		t.Errorf("flat = %#v", flat)
	}
	errResult, _ := parseMCPJSON(`{"isError":true,"content":[]}`)
	none := flattenMCPToolResult(errResult)
	if !none.IsError || none.Content != "The tool returned no content." {
		t.Errorf("none = %#v", none)
	}
	structured, _ := parseMCPJSON(`{"structuredContent":{"x":1,"s":"a\"b"}}`)
	structuredOut := flattenMCPToolResult(structured)
	if structuredOut.IsError || structuredOut.Content != `{"x":1,"s":"a\"b"}` {
		t.Errorf("structured = %#v", structuredOut)
	}
}

func TestMCPConfigAndSlugs(t *testing.T) {
	claudeConfig := `{
      "mcpServers": {
        "Files": {
          "command": "C:\\Program Files\\nodejs\\node.exe",
          "args": ["server.js", "--stdio"],
          "env": {"TOKEN": "abc", "NUM": 1}
        },
        "Remote": {
          "url": "https://example.invalid/mcp",
          "headers": {"Authorization": "Bearer s3cret"}
        },
        "Off": {"command": "tool.exe", "disabled": true},
        "Broken": {"args": ["x"]},
        "Bad": "not-an-object"
      }
    }`
	claude := parseMCPConfig(claudeConfig)
	if len(claude) != 3 {
		t.Fatalf("claude servers = %#v", claude)
	}
	if claude[0].Name != "Files" || claude[0].Slug != "files" || !claude[0].Enabled ||
		claude[0].Transport != mcpTransportStdio || claude[0].Command != `C:\Program Files\nodejs\node.exe` ||
		len(claude[0].Args) != 2 || claude[0].Args[0] != "server.js" || claude[0].Args[1] != "--stdio" {
		t.Errorf("claude[0] = %#v", claude[0])
	}
	if len(claude[0].Env) != 1 || claude[0].Env[0] != [2]string{"TOKEN", "abc"} {
		t.Errorf("claude[0].env = %#v", claude[0].Env)
	}
	if claude[0].Summary() != `C:\Program Files\nodejs\node.exe server.js --stdio` {
		t.Errorf("summary = %q", claude[0].Summary())
	}
	if claude[1].Name != "Remote" || claude[1].Slug != "remote" || claude[1].Transport != mcpTransportHTTP ||
		claude[1].URL != "https://example.invalid/mcp" || claude[1].HeaderName != "Authorization" ||
		claude[1].HeaderValue != "Bearer s3cret" {
		t.Errorf("claude[1] = %#v", claude[1])
	}
	if claude[2].Name != "Off" || claude[2].Enabled || claude[2].Command != "tool.exe" {
		t.Errorf("claude[2] = %#v", claude[2])
	}

	upstreamConfig := `[
      {"name":"Local Tools","slug":"local-tools","isEnabled":true,
       "transport":{"stdio":{"command":"fake.exe","arguments":["--mcp"],"environmentKeys":["K"]}}},
      {"name":"Local Tools","slug":"local-tools","isEnabled":false,
       "transport":{"stdio":{"_0":"other.exe","_1":["-x"]}}},
      {"name":"Cloud","slug":"cloud",
       "transport":{"http":{"url":"https://example.invalid/rpc","headerName":"X-Key","headerValue":"k"}}},
      {"name":"Invalid","transport":{"http":{"headerName":"X"}}},
      {"name":"","transport":{"stdio":{"command":"x.exe"}}}
    ]`
	upstream := parseMCPConfig(upstreamConfig)
	if len(upstream) != 3 {
		t.Fatalf("upstream servers = %#v", upstream)
	}
	if upstream[0].Name != "Local Tools" || upstream[0].Slug != "local-tools" || !upstream[0].Enabled ||
		upstream[0].Command != "fake.exe" || len(upstream[0].Args) != 1 || upstream[0].Args[0] != "--mcp" {
		t.Errorf("upstream[0] = %#v", upstream[0])
	}
	if upstream[1].Slug != "local-tools-2" || upstream[1].Enabled || upstream[1].Command != "other.exe" ||
		len(upstream[1].Args) != 1 || upstream[1].Args[0] != "-x" {
		t.Errorf("upstream[1] = %#v", upstream[1])
	}
	if upstream[2].Transport != mcpTransportHTTP || upstream[2].HeaderName != "X-Key" || upstream[2].HeaderValue != "k" {
		t.Errorf("upstream[2] = %#v", upstream[2])
	}
	if len(parseMCPConfig("")) != 0 || len(parseMCPConfig("[]")) != 0 || len(parseMCPConfig("{}")) != 0 {
		t.Error("empty configs should yield no servers")
	}

	if normalizeMCPSlug("My  Fancy__Server!!") != "my-fancy-server" ||
		normalizeMCPSlug("!!!") != "server" ||
		normalizeMCPSlug("Server Name That Is Much Too Long To Keep") != "server-name-that-is-much" {
		t.Error("normalizeSlug mismatch")
	}
	if makeMCPSlug("a", map[string]bool{"a": true}) != "a-2" ||
		makeMCPSlug("a", map[string]bool{"a": true, "a-2": true}) != "a-3" {
		t.Error("makeSlug mismatch")
	}

	section := func(lines ...string) []string { return lines }
	if mcpEnabledFromSection(nil) || mcpEnabledFromSection(section("enabled=0")) ||
		mcpEnabledFromSection(section("enabled=off")) || mcpEnabledFromSection(section("other=1")) ||
		mcpEnabledFromSection(section("enabled=false")) {
		t.Error("MCP enabled should default off")
	}
	if !mcpEnabledFromSection(section("other=0", "enabled=1")) || !mcpEnabledFromSection(section(" enabled = ON ")) {
		t.Error("MCP enabled should be on for truthy values")
	}
	if mcpServerToolsEnabled(nil, "fake") || mcpServerToolsEnabled(section("enabled=1"), "fake") ||
		mcpServerToolsEnabled(section("tools.fake=0"), "fake") || mcpServerToolsEnabled(section("tools.other=1"), "fake") {
		t.Error("tools opt-in should default off")
	}
	if !mcpServerToolsEnabled(section("tools.fake=1"), "fake") ||
		!mcpServerToolsEnabled(section(" tools.fake = on "), "fake") || mcptoolsSettingKey("fake") != "tools.fake" {
		t.Error("tools opt-in cases")
	}
}

// TestMCPFakeServerHelper is the stdio fake server: when invoked as the test
// binary by mcpClient tests, it speaks JSON-RPC over stdin/stdout and exits
// without returning to the testing framework so no PASS line pollutes stdout.
func TestMCPFakeServerHelper(t *testing.T) {
	if os.Getenv("NANOCAST_TEST_MCP_HELPER") != "1" {
		t.Skip("helper process only")
	}
	serveFakeMCP()
	os.Exit(0)
}

func serveFakeMCP() {
	reader := bufio.NewReader(os.Stdin)
	send := func(s string) {
		_, _ = fmt.Fprintln(os.Stdout, s)
	}
	resultFor := func(idJSON, result string) string {
		return `{"jsonrpc":"2.0","id":` + idJSON + `,"result":` + result + `}`
	}
	failFor := func(idJSON, message string) string {
		var sb strings.Builder
		sb.WriteString(`{"jsonrpc":"2.0","id":` + idJSON + `,"error":{"code":-32602,"message":`)
		mcpEscapeInto(&sb, message)
		sb.WriteString(`}}`)
		return sb.String()
	}
	for {
		line, err := reader.ReadString('\n')
		if err != nil {
			return
		}
		line = strings.TrimSpace(line)
		if line == "" {
			continue
		}
		msg := parseMCPMessage(line)
		if msg.Kind == mcpMsgInvalid || msg.Kind == mcpMsgNotification {
			continue
		}
		if msg.Kind != mcpMsgRequest {
			continue
		}
		idJSON := msg.IDJson
		switch msg.Method {
		case "initialize":
			send(resultFor(idJSON, `{"protocolVersion":"2025-06-18","capabilities":{},"serverInfo":{"name":"fake","version":"1"}}`))
		case "tools/list":
			send(resultFor(idJSON, `{"tools":[`+
				`{"name":"echo","description":"Echo text","inputSchema":{"type":"object","properties":{"text":{"type":"string"}}}},`+
				`{"name":"fail","description":"Always fails","inputSchema":{"type":"object"}},`+
				`{"name":"env","description":"Reads env","inputSchema":{"type":"object"}}]}`))
		case "tools/call":
			params := msg.Params
			name := ""
			if n := params.get("name"); n != nil && n.Kind == mcpJSONString {
				name = n.Str
			}
			args := params.get("arguments")
			text := ""
			if a := args.get("text"); a != nil && a.Kind == mcpJSONString {
				text = a.Str
			}
			switch name {
			case "echo":
				var content strings.Builder
				mcpEscapeInto(&content, "echo: "+text)
				send(resultFor(idJSON, `{"content":[{"type":"text","text":`+content.String()+`}]}`))
			case "fail":
				send(resultFor(idJSON, `{"isError":true,"content":[{"type":"text","text":"boom"}]}`))
			case "env":
				var content strings.Builder
				mcpEscapeInto(&content, os.Getenv("MCP_TEST_VAR"))
				send(resultFor(idJSON, `{"content":[{"type":"text","text":`+content.String()+`}]}`))
			default:
				send(failFor(idJSON, "Unknown tool: "+name))
			}
		default:
			send(failFor(idJSON, "unknown method"))
		}
	}
}

func fakeStdioServer(t *testing.T) mcpServer {
	t.Helper()
	return mcpServer{
		Name:    "Fake",
		Slug:    "fake",
		Enabled: true,
		Command: os.Args[0],
		Args:    []string{"-test.run=^TestMCPFakeServerHelper$", "--", "--mcp"},
		Env:     [][2]string{{"NANOCAST_TEST_MCP_HELPER", "1"}, {"MCP_TEST_VAR", "hello-env"}},
	}
}

func TestMCPStdioClient(t *testing.T) {
	server := fakeStdioServer(t)
	client := newMCPClient(server)
	if err := client.connect(); err != nil {
		t.Fatalf("connect: %v", err)
	}
	defer client.disconnect()
	if !client.connected {
		t.Fatal("not connected")
	}
	tools, err := client.listTools()
	if err != nil {
		t.Fatalf("listTools: %v", err)
	}
	if len(tools) != 3 || tools[0].Name != "echo" || tools[0].Description != "Echo text" ||
		tools[1].Name != "fail" || tools[2].Name != "env" {
		t.Fatalf("tools = %#v", tools)
	}
	if !strings.Contains(tools[0].InputSchema, `"text"`) {
		t.Errorf("echo inputSchema = %q", tools[0].InputSchema)
	}
	out, err := client.callTool("echo", `{"text":"hi \"there\""}`)
	if err != nil || out.IsError || out.Content != `echo: hi "there"` {
		t.Fatalf("echo = %#v, %v", out, err)
	}
	out, err = client.callTool("echo", "not json")
	if err != nil || out.Content != "echo: " {
		t.Fatalf("non-json args = %#v, %v", out, err)
	}
	out, err = client.callTool("fail", "{}")
	if err != nil || !out.IsError || out.Content != "boom" {
		t.Fatalf("fail = %#v, %v", out, err)
	}
	out, err = client.callTool("env", "{}")
	if err != nil || out.Content != "hello-env" {
		t.Fatalf("env = %#v, %v", out, err)
	}
	if _, err := client.callTool("nope", "{}"); err == nil || err.Error() != "Unknown tool: nope" {
		t.Fatalf("unknown tool err = %v", err)
	}
	client.disconnect()
	if client.connected {
		t.Error("still connected after disconnect")
	}
	if _, err := client.callTool("echo", "{}"); err == nil || err.Error() != "The server is not running." {
		t.Errorf("after disconnect err = %v", err)
	}
	if err := client.connect(); err != nil {
		t.Fatalf("reconnect: %v", err)
	}
	if tools, err := client.listTools(); err != nil || len(tools) != 3 {
		t.Errorf("reconnect listTools = %v, %v", len(tools), err)
	}
	client.disconnect()
}

func TestMCPManager(t *testing.T) {
	server := fakeStdioServer(t)
	manager := newMCPManager([]mcpServer{server, server})
	if len(manager.servers) != 2 {
		t.Fatal("servers not stored")
	}
	if manager.connected(0) {
		t.Error("connected before connect")
	}
	if _, err := manager.callTool(1, "echo", "{}"); err == nil || err.Error() != "The server is not running." {
		t.Errorf("call before connect err = %v", err)
	}
	if err := manager.connect(0); err != nil {
		t.Fatalf("connect 0: %v", err)
	}
	if !manager.connected(0) || manager.connected(1) {
		t.Error("unexpected connection states")
	}
	if tools, err := manager.listTools(0); err != nil || len(tools) != 3 {
		t.Errorf("manager listTools = %v, %v", len(tools), err)
	}
	if out, err := manager.callTool(0, "echo", `{"text":"x"}`); err != nil || out.Content != "echo: x" {
		t.Errorf("manager callTool = %#v, %v", out, err)
	}
	manager.disconnectAll()
	if manager.connected(0) {
		t.Error("still connected after disconnectAll")
	}
	defer manager.disconnectAll()
}

func TestMCPChatToolLoopPieces(t *testing.T) {
	server := fakeStdioServer(t)
	client := newMCPClient(server)
	if err := client.connect(); err != nil {
		t.Fatalf("connect: %v", err)
	}
	defer client.disconnect()
	offered, err := client.listTools()
	if err != nil {
		t.Fatal(err)
	}
	var definitions []aiTool
	for _, tool := range offered {
		definitions = append(definitions, aiTool{Name: "mcp__fake__" + tool.Name, Description: tool.Description, ParametersJSON: tool.InputSchema})
	}
	first := aiRequest{
		Model:    "fake-model",
		Tools:    definitions,
		Messages: []aiMessage{{Role: "user", Text: "run echo"}},
	}
	body := aiRequestBody(aiOpenAICompatible, first)
	if !strings.Contains(body, `"tools"`) || !strings.Contains(body, `"mcp__fake__echo"`) {
		t.Errorf("first body = %s", body)
	}
	decoder := newAIDecoder(aiOpenAICompatible, "")
	stream := "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_1\",\"type\":\"function\"," +
		"\"function\":{\"name\":\"mcp__fake__echo\",\"arguments\":\"{\\\"text\\\":\\\"hi\\\"}\"}}]}}]}\n\n" +
		"data: [DONE]\n\n"
	if _, err := decoder.feed([]byte(stream)); err != nil || !decoder.isTerminal() {
		t.Fatalf("decoder feed err=%v terminal=%v", err, decoder.isTerminal())
	}
	decoded := decoder.toolCallsList()
	if len(decoded) != 1 || decoded[0].Name != "mcp__fake__echo" {
		t.Fatalf("decoded = %#v", decoded)
	}
	out, err := client.callTool("echo", decoded[0].ArgumentsJSON)
	if err != nil || out.IsError || out.Content != "echo: hi" {
		t.Fatalf("tool call = %#v, %v", out, err)
	}
	follow := aiRequest{
		Model: "fake-model",
		Tools: definitions,
		Messages: []aiMessage{
			{Role: "user", Text: "run echo"},
			{Role: "assistant", ToolCalls: []aiToolCall{{ID: decoded[0].ID, Name: decoded[0].Name, ArgumentsJSON: decoded[0].ArgumentsJSON}}},
			{Role: "tool", Text: out.Content, ToolCallID: decoded[0].ID},
		},
	}
	followOpenAI := aiRequestBody(aiOpenAICompatible, follow)
	if !strings.Contains(followOpenAI, `"tool_call_id":"call_1"`) || !strings.Contains(followOpenAI, `"content":"echo: hi"`) {
		t.Errorf("followOpenAI = %s", followOpenAI)
	}
	followAnthropic := aiRequestBody(aiAnthropic, follow)
	if !strings.Contains(followAnthropic, `"type":"tool_use"`) || !strings.Contains(followAnthropic, `"type":"tool_result"`) ||
		!strings.Contains(followAnthropic, `"content":"echo: hi"`) {
		t.Errorf("followAnthropic = %s", followAnthropic)
	}
}

func TestMCPClientBadConfig(t *testing.T) {
	server := fakeStdioServer(t)
	missing := server
	missing.Command = "definitely-not-an-mcp-server-xyz.exe"
	bad := newMCPClient(missing)
	if err := bad.connect(); err == nil || bad.connected {
		t.Errorf("bad command connect err=%v connected=%v", err, bad.connected)
	}
	badURL := mcpServer{Name: "Bad", Slug: "bad", Enabled: true, Transport: mcpTransportHTTP, URL: "ftp://example.invalid/mcp"}
	badHTTP := newMCPClient(badURL)
	if err := badHTTP.connect(); err == nil || err.Error() != "The server address is not valid." {
		t.Errorf("bad url err = %v", err)
	}
}

func TestMCPStreamableHTTP(t *testing.T) {
	const sessionID = "sess-42"
	var mu sync.Mutex
	requests := 0
	return404 := false
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		body, _ := io.ReadAll(r.Body)
		root, ok := parseMCPJSON(string(body))
		if !ok {
			http.Error(w, "bad json", 400)
			return
		}
		method := ""
		if m := root.get("method"); m != nil {
			method = m.Str
		}
		idJSON := "null"
		if id := root.get("id"); id != nil {
			idJSON = serializeMCPJSON(id)
		}
		mu.Lock()
		requests++
		reqNum := requests
		do404 := return404
		return404 = false
		mu.Unlock()
		if r.Header.Get("MCP-Protocol-Version") != mcpProtocolVersion ||
			r.Header.Get("X-Key") != "secret" || r.Header.Get("Content-Type") != "application/json" {
			t.Errorf("headers = %v", r.Header)
		}
		if method == "initialize" {
			if r.Header.Get("Mcp-Session-Id") != "" {
				t.Errorf("initialize should not carry session id")
			}
			w.Header().Set("Content-Type", "application/json")
			w.Header().Set("Mcp-Session-Id", sessionID)
			_, _ = fmt.Fprintf(w, `{"jsonrpc":"2.0","id":%s,"result":{"protocolVersion":"2025-06-18","capabilities":{}}}`, idJSON)
			return
		}
		if r.Header.Get("Mcp-Session-Id") != sessionID {
			t.Errorf("request %d missing session id: %q", reqNum, r.Header.Get("Mcp-Session-Id"))
		}
		if do404 {
			w.WriteHeader(404)
			return
		}
		switch method {
		case "notifications/initialized":
			w.WriteHeader(202)
		case "tools/list":
			w.Header().Set("Content-Type", "text/event-stream; charset=utf-8")
			_, _ = fmt.Fprintf(w, "data: {\"jsonrpc\":\"2.0\",\"method\":\"notifications/progress\"}\n\n")
			_, _ = fmt.Fprintf(w, "data: {\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"tools\":[{\"name\":\"echo\",\"description\":\"Echo\",\"inputSchema\":{\"type\":\"object\"}}]}}\n\n", idJSON)
		case "tools/call":
			w.Header().Set("Content-Type", "application/json; charset=utf-8")
			_, _ = fmt.Fprintf(w, `{"jsonrpc":"2.0","id":%s,"result":{"content":[{"type":"text","text":"http: ok"}]}}`, idJSON)
		default:
			w.WriteHeader(500)
		}
	}))
	defer server.Close()

	srv := mcpServer{
		Name: "Remote", Slug: "remote", Enabled: true, Transport: mcpTransportHTTP,
		URL: server.URL + "/mcp", HeaderName: "X-Key", HeaderValue: "secret",
	}
	client := newMCPClient(srv)
	if err := client.connect(); err != nil {
		t.Fatalf("connect: %v", err)
	}
	if client.sessionID != sessionID {
		t.Errorf("session id = %q", client.sessionID)
	}
	tools, err := client.listTools()
	if err != nil || len(tools) != 1 || tools[0].Name != "echo" {
		t.Fatalf("listTools = %#v, %v", tools, err)
	}
	out, err := client.callTool("echo", `{"text":"hi"}`)
	if err != nil || out.Content != "http: ok" {
		t.Fatalf("callTool = %#v, %v", out, err)
	}
	mu.Lock()
	return404 = true
	mu.Unlock()
	if _, err := client.listTools(); err == nil || err.Error() != "The server ended the session." {
		t.Fatalf("404 err = %v", err)
	}
	if client.sessionID != "" {
		t.Errorf("session id not cleared on 404: %q", client.sessionID)
	}
	client.disconnect()
}

func TestMCPStreamableHTTPStatusErrors(t *testing.T) {
	for _, tc := range []struct {
		status int
		want   string
	}{
		{401, "The server rejected NanoCast's credentials."},
		{403, "The server rejected NanoCast's credentials."},
		{500, "The server answered HTTP 500."},
	} {
		srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			body, _ := io.ReadAll(r.Body)
			root, _ := parseMCPJSON(string(body))
			idJSON := "null"
			if root != nil {
				if id := root.get("id"); id != nil {
					idJSON = serializeMCPJSON(id)
				}
			}
			if root != nil && root.get("method") != nil {
				if root.get("method").Str == "initialize" {
					w.Header().Set("Content-Type", "application/json")
					_, _ = fmt.Fprintf(w, `{"jsonrpc":"2.0","id":%s,"result":{}}`, idJSON)
					return
				}
				if root.get("method").Str == "notifications/initialized" {
					w.WriteHeader(202)
					return
				}
			}
			w.WriteHeader(tc.status)
		}))
		client := newMCPClient(mcpServer{Name: "R", Slug: "r", Enabled: true, Transport: mcpTransportHTTP, URL: srv.URL})
		if err := client.connect(); err != nil {
			srv.Close()
			t.Fatalf("status %d connect: %v", tc.status, err)
		}
		if _, err := client.listTools(); err == nil || err.Error() != tc.want {
			t.Errorf("status %d err = %v, want %q", tc.status, err, tc.want)
		}
		client.disconnect()
		srv.Close()
	}
}

func TestMCPConfigFile(t *testing.T) {
	dir := t.TempDir()
	path := mcpConfigPath(dir)
	content := "\xef\xbb\xbf" + `{"mcpServers":{"One":{"command":"a.exe","args":["--x"]}}}`
	if err := os.WriteFile(path, []byte(content), 0o600); err != nil {
		t.Fatal(err)
	}
	servers := mcpLoadServers(dir)
	if len(servers) != 1 || servers[0].Name != "One" || servers[0].Command != "a.exe" || len(servers[0].Args) != 1 {
		t.Errorf("loaded servers = %#v", servers)
	}
	// Wait briefly so the test's subprocess cleanup is complete before exit.
	time.Sleep(10 * time.Millisecond)
}
