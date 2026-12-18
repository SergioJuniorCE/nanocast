package main

import (
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"
)

func joinDeltas(deltas []string) string { return strings.Join(deltas, "") }

func decodeJSONMap(t *testing.T, s string) map[string]any {
	t.Helper()
	var m map[string]any
	if err := json.Unmarshal([]byte(s), &m); err != nil {
		t.Fatalf("invalid JSON %q: %v", s, err)
	}
	return m
}

func TestAIRequestBodies(t *testing.T) {
	openai := aiRequest{
		System: "Be brief",
		Model:  "gpt-4o-mini",
		Messages: []aiMessage{
			{Role: "user", Text: "Hi \"there\"\n"},
			{Role: "assistant", Text: "Hello"},
		},
	}
	body := aiRequestBody(aiOpenAICompatible, openai)
	want := `{"model":"gpt-4o-mini","stream":true,"messages":[{"role":"system","content":"Be brief"},{"role":"user","content":"Hi \"there\"\n"},{"role":"assistant","content":"Hello"}]}`
	if body != want {
		t.Errorf("openai body = %s\nwant %s", body, want)
	}

	noSystem := aiRequest{Model: "local", Messages: []aiMessage{{Role: "user", Text: "hi"}}}
	if got, want := aiRequestBody(aiOpenAICompatible, noSystem),
		`{"model":"local","stream":true,"messages":[{"role":"user","content":"hi"}]}`; got != want {
		t.Errorf("no-system body = %s", got)
	}

	anthropic := aiRequest{
		System: "Reply in French",
		Model:  "claude-sonnet-4-5",
		Messages: []aiMessage{
			{Role: "user", Text: "Hello"},
			{Role: "system", Text: "Also be polite"},
			{Role: "assistant", Text: "Bonjour"},
		},
	}
	abody := aiRequestBody(aiAnthropic, anthropic)
	for _, needle := range []string{
		`"model":"claude-sonnet-4-5"`,
		`"max_tokens":32000`,
		`"stream":true`,
		`"system":"Reply in French\n\nAlso be polite"`,
		`{"role":"user","content":"Hello"},{"role":"assistant","content":"Bonjour"}`,
	} {
		if !strings.Contains(abody, needle) {
			t.Errorf("anthropic body missing %s: %s", needle, abody)
		}
	}
	if strings.Contains(abody, `Also be polite","content`) {
		t.Errorf("system message leaked into messages: %s", abody)
	}

	blank := aiRequest{Model: "m", Messages: []aiMessage{{Role: "user", Text: "  "}, {Role: "user", Text: "real"}}}
	if !strings.Contains(aiRequestBody(aiAnthropic, blank), `"content":"real"`) {
		t.Error("anthropic blank message not dropped")
	}
	if !strings.Contains(aiRequestBody(aiOpenAICompatible, blank), `"content":"real"`) {
		t.Error("openai blank message not dropped")
	}
}

func TestAIToolRequestBodies(t *testing.T) {
	echo := aiTool{Name: "echo", Description: "Echo text", ParametersJSON: `{"type":"object","properties":{"text":{"type":"string"}}}`}
	bare := aiTool{Name: "bare", ParametersJSON: "not json"}
	openai := aiRequest{
		Model: "gpt-4o-mini",
		Tools: []aiTool{echo, bare},
		Messages: []aiMessage{
			{Role: "user", Text: "Use echo"},
			{Role: "assistant", Text: "Checking", ToolCalls: []aiToolCall{{ID: "call_1", Name: "echo", ArgumentsJSON: `{"text":"hi"}`}}},
			{Role: "tool", Text: "echo: hi", ToolCallID: "call_1"},
			{Role: "tool", Text: "boom", ToolCallID: "call_2", ToolError: true},
			{Role: "assistant", ToolCalls: []aiToolCall{{ID: "call_3", Name: "bare", ArgumentsJSON: "{}"}}},
		},
	}
	parsed := decodeJSONMap(t, aiRequestBody(aiOpenAICompatible, openai))
	tools := parsed["tools"].([]any)
	if len(tools) != 2 {
		t.Fatalf("tools = %#v", tools)
	}
	t0 := tools[0].(map[string]any)
	fn0 := t0["function"].(map[string]any)
	if t0["type"] != "function" || fn0["name"] != "echo" || fn0["description"] != "Echo text" {
		t.Errorf("tool 0 = %#v", t0)
	}
	if fn0["parameters"].(map[string]any)["properties"] == nil {
		t.Errorf("tool 0 parameters = %#v", fn0["parameters"])
	}
	fn1 := tools[1].(map[string]any)["function"].(map[string]any)
	if _, has := fn1["description"]; has {
		t.Errorf("blank description should be omitted: %#v", fn1)
	}
	p1 := fn1["parameters"].(map[string]any)
	if len(p1) != 1 || p1["type"] != "object" {
		t.Errorf("invalid schema fallback = %#v", p1)
	}
	msgs := parsed["messages"].([]any)
	if len(msgs) != 5 {
		t.Fatalf("messages count = %d", len(msgs))
	}
	assistant := msgs[1].(map[string]any)
	calls := assistant["tool_calls"].([]any)
	call := calls[0].(map[string]any)
	if call["id"] != "call_1" || call["function"].(map[string]any)["name"] != "echo" ||
		call["function"].(map[string]any)["arguments"] != `{"text":"hi"}` {
		t.Errorf("assistant tool call = %#v", call)
	}
	if msgs[2].(map[string]any)["role"] != "tool" || msgs[2].(map[string]any)["tool_call_id"] != "call_1" ||
		msgs[2].(map[string]any)["content"] != "echo: hi" {
		t.Errorf("tool message = %#v", msgs[2])
	}
	if assistant["content"] != "Checking" {
		t.Errorf("assistant content = %#v", assistant["content"])
	}
	callOnly := msgs[4].(map[string]any)
	if callOnly["content"] != nil {
		t.Errorf("call-only content should be null, got %#v", callOnly["content"])
	}
	if len(callOnly["tool_calls"].([]any)) != 1 {
		t.Errorf("call-only tool_calls = %#v", callOnly["tool_calls"])
	}

	anthropic := aiRequest{
		Model: "claude-sonnet-4-5",
		Tools: []aiTool{echo, bare},
		Messages: []aiMessage{
			{Role: "user", Text: "Use echo"},
			{Role: "assistant", Text: "Checking", ToolCalls: []aiToolCall{{ID: "call_1", Name: "echo", ArgumentsJSON: `{"text":"hi"}`}}},
			{Role: "tool", Text: "echo: hi", ToolCallID: "call_1"},
			{Role: "tool", Text: "boom", ToolCallID: "call_2", ToolError: true},
		},
	}
	a := decodeJSONMap(t, aiRequestBody(aiAnthropic, anthropic))
	atools := a["tools"].([]any)
	if len(atools) != 2 {
		t.Fatalf("anthropic tools = %#v", atools)
	}
	at0 := atools[0].(map[string]any)
	if at0["name"] != "echo" || at0["input_schema"].(map[string]any)["properties"] == nil {
		t.Errorf("anthropic tool 0 = %#v", at0)
	}
	at1 := atools[1].(map[string]any)
	if at1["input_schema"].(map[string]any)["type"] == nil {
		t.Errorf("anthropic tool 1 fallback = %#v", at1)
	}
	am := a["messages"].([]any)
	if len(am) != 3 {
		t.Fatalf("anthropic messages = %d", len(am))
	}
	if am[0].(map[string]any)["role"] != "user" || am[0].(map[string]any)["content"] != "Use echo" {
		t.Errorf("anthropic msg 0 = %#v", am[0])
	}
	if am[1].(map[string]any)["role"] != "assistant" {
		t.Errorf("anthropic msg 1 = %#v", am[1])
	}
	blocks := am[1].(map[string]any)["content"].([]any)
	if len(blocks) != 2 {
		t.Fatalf("assistant blocks = %#v", blocks)
	}
	if blocks[0].(map[string]any)["type"] != "text" || blocks[0].(map[string]any)["text"] != "Checking" {
		t.Errorf("text block = %#v", blocks[0])
	}
	toolUse := blocks[1].(map[string]any)
	if toolUse["type"] != "tool_use" || toolUse["id"] != "call_1" || toolUse["name"] != "echo" ||
		toolUse["input"].(map[string]any)["text"] != "hi" {
		t.Errorf("tool_use block = %#v", toolUse)
	}
	results := am[2].(map[string]any)["content"].([]any)
	if len(results) != 2 {
		t.Fatalf("tool results = %#v", results)
	}
	r0 := results[0].(map[string]any)
	if r0["type"] != "tool_result" || r0["tool_use_id"] != "call_1" || r0["content"] != "echo: hi" {
		t.Errorf("tool result 0 = %#v", r0)
	}
	if _, has := r0["is_error"]; has {
		t.Errorf("non-error result should omit is_error: %#v", r0)
	}
	r1 := results[1].(map[string]any)
	if r1["tool_use_id"] != "call_2" || r1["is_error"] != true {
		t.Errorf("tool result 1 = %#v", r1)
	}

	fallback := aiRequest{
		Model:    "m",
		Messages: []aiMessage{{Role: "assistant", ToolCalls: []aiToolCall{{ID: "c", Name: "t", ArgumentsJSON: "oops"}}}},
	}
	fb := decodeJSONMap(t, aiRequestBody(aiAnthropic, fallback))
	input := fb["messages"].([]any)[0].(map[string]any)["content"].([]any)[0].(map[string]any)["input"]
	if _, ok := input.(map[string]any); !ok {
		t.Errorf("fallback input = %#v", input)
	}
	if strings.Contains(aiRequestBody(aiAnthropic, fallback), `"tools"`) {
		t.Error("no tools should mean no tools field")
	}
}

func TestAIEndpoints(t *testing.T) {
	cases := []struct {
		p    aiProvider
		base string
		want string
	}{
		{aiOpenAICompatible, "", "https://api.openai.com/v1/chat/completions"},
		{aiOpenAICompatible, "https://api.openai.com/v1/", "https://api.openai.com/v1/chat/completions"},
		{aiOpenAICompatible, "http://localhost:11434/v1", "http://localhost:11434/v1/chat/completions"},
		{aiOpenAICompatible, "https://x/v1/chat/completions", "https://x/v1/chat/completions"},
		{aiAnthropic, "", "https://api.anthropic.com/v1/messages"},
		{aiAnthropic, "https://api.anthropic.com/", "https://api.anthropic.com/v1/messages"},
		{aiAnthropic, "https://proxy/v1/messages", "https://proxy/v1/messages"},
	}
	for _, c := range cases {
		if got := aiEndpointURL(c.p, c.base); got != c.want {
			t.Errorf("endpointUrl(%v, %q) = %q, want %q", c.p, c.base, got, c.want)
		}
	}
	host, target, err := aiCrackEndpoint("http://localhost:11434/v1/chat/completions")
	if err != nil || host != "localhost" || target != "/v1/chat/completions" {
		t.Errorf("crack loopback = %q %q %v", host, target, err)
	}
	if _, _, err := aiCrackEndpoint("http://example.com/v1"); err == nil ||
		err.Error() != "Remote AI providers require an HTTPS base URL." {
		t.Errorf("crack remote http error = %v", err)
	}
	if _, _, err := aiCrackEndpoint("ftp://localhost/v1"); err == nil {
		t.Error("ftp endpoint should fail")
	}
	if _, _, err := aiCrackEndpoint(""); err == nil {
		t.Error("empty endpoint should fail")
	}
}

func TestAISettings(t *testing.T) {
	c := aiConfig{Enabled: true, Provider: aiAnthropic}
	section := []string{
		"enabled=0", "provider=anthropic", "model=claude-x", "base URL=bad",
		"baseUrl= https://proxy ", "apiKey=secret",
	}
	aiParseSettings(section, &c)
	if c.Enabled || c.Provider != aiAnthropic || c.Model != "claude-x" ||
		c.BaseURL != "https://proxy" || c.APIKey != "" {
		t.Errorf("parsed config = %+v", c)
	}
	aiParseSettings([]string{"enabled=yes"}, &c)
	if !c.Enabled || c.Provider != aiOpenAICompatible || c.BaseURL != "https://api.openai.com/v1" {
		t.Errorf("defaults config = %+v", c)
	}
	if aiParseProvider("OpenAI-Compatible") != aiOpenAICompatible || aiParseProvider(" Anthropic ") != aiAnthropic {
		t.Error("provider parsing")
	}
	aiParseSettings([]string{"provider=openai", "model=local", "baseUrl=http://localhost:11434/v1"}, &c)
	if c.BaseURL != "http://localhost:11434/v1" || c.Model != "local" {
		t.Errorf("local config = %+v", c)
	}
}

func TestAISSEParser(t *testing.T) {
	p := &aiSSEParser{}
	if got := p.feed([]byte("data: hel")); len(got) != 0 {
		t.Fatalf("partial frame yielded %v", got)
	}
	if got := p.feed([]byte("lo\n\n")); len(got) != 1 || got[0] != "hello" {
		t.Fatalf("frame = %v", got)
	}
	if got := p.feed([]byte(": keepalive\r\n\r\ndata:one\ndata: two\r\n\r\n")); len(got) != 1 || got[0] != "one\ntwo" {
		t.Fatalf("multi-line = %v", got)
	}
	if got := p.feed([]byte("event: x\ndata: tail")); len(got) != 0 {
		t.Fatalf("tail yielded early: %v", got)
	}
	if got := p.finish(); len(got) != 1 || got[0] != "tail" {
		t.Fatalf("finish = %v", got)
	}
	if got := p.feed([]byte("data:no-space\n\n")); len(got) != 1 || got[0] != "no-space" {
		t.Fatalf("no-space = %v", got)
	}
	if got := p.feed([]byte("data\n\n")); len(got) != 1 || got[0] != "" {
		t.Fatalf("empty data = %v", got)
	}
	if got := p.feed([]byte(": only comment\n\n")); len(got) != 0 {
		t.Fatalf("comment = %v", got)
	}
}

func TestAIOpenAIDecoder(t *testing.T) {
	fixture := "data: {\"id\":\"chatcmpl-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\"}}]}\n\n" +
		"data: {\"id\":\"chatcmpl-1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Hel\"}}]}\n\n" +
		"data: {\"id\":\"chatcmpl-1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"lo \\u263a\"}}]}\n\n" +
		"data: {\"id\":\"chatcmpl-1\",\"choices\":[],\"usage\":{\"prompt_tokens\":3,\"completion_tokens\":2}}\n\n" +
		"data: [DONE]\n\n"
	d := newAIDecoder(aiOpenAICompatible, "")
	var deltas []string
	for i := 0; i < len(fixture); i += 7 {
		end := min(i+7, len(fixture))
		got, err := d.feed([]byte(fixture[i:end]))
		if err != nil {
			t.Fatalf("feed error: %v", err)
		}
		deltas = append(deltas, got...)
	}
	if !d.isTerminal() || joinDeltas(deltas) != "Hello ☺" {
		t.Errorf("openai deltas = %q terminal=%v", joinDeltas(deltas), d.isTerminal())
	}
	more, err := d.feed([]byte("data: {\"choices\":[{\"delta\":{\"content\":\"ignored\"}}]}\n\n"))
	if err != nil || len(more) != 0 {
		t.Errorf("after terminal = %v %v", more, err)
	}

	errFixture := "data: {\"error\":{\"message\":\"upstream rate limit\"}}\n\n"
	ed := newAIDecoder(aiOpenAICompatible, "")
	var derr error
	for i := 0; i < len(errFixture); i++ {
		_, derr = ed.feed([]byte{errFixture[i]})
		if derr != nil {
			break
		}
	}
	if !ed.isTerminal() || derr == nil || derr.Error() != "upstream rate limit" {
		t.Errorf("error payload = %v terminal=%v", derr, ed.isTerminal())
	}

	malformed := newAIDecoder(aiOpenAICompatible, "")
	_, err = malformed.feed([]byte("data: not json\n\n"))
	if err == nil || !malformed.isTerminal() || err.Error() != "The provider returned malformed streaming data." {
		t.Errorf("malformed = %v terminal=%v", err, malformed.isTerminal())
	}
}

func TestAIAnthropicDecoder(t *testing.T) {
	fixture := "event: message_start\n" +
		"data: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\",\"usage\":{\"input_tokens\":4}}}\n\n" +
		"event: content_block_start\n" +
		"data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n" +
		"event: ping\n" +
		"data: {\"type\":\"ping\"}\n\n" +
		"event: content_block_delta\n" +
		"data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi\"}}\n\n" +
		"event: content_block_delta\n" +
		"data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\" there\"}}\n\n" +
		"event: content_block_stop\n" +
		"data: {\"type\":\"content_block_stop\",\"index\":0}\n\n" +
		"event: message_delta\n" +
		"data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":{\"output_tokens\":2}}\n\n" +
		"event: message_stop\n" +
		"data: {\"type\":\"message_stop\"}\n\n"
	d := newAIDecoder(aiAnthropic, "")
	var deltas []string
	for i := 0; i < len(fixture); i += 11 {
		end := min(i+11, len(fixture))
		got, err := d.feed([]byte(fixture[i:end]))
		if err != nil {
			t.Fatalf("feed error: %v", err)
		}
		deltas = append(deltas, got...)
	}
	if !d.isTerminal() || joinDeltas(deltas) != "Hi there" {
		t.Errorf("anthropic deltas = %q terminal=%v", joinDeltas(deltas), d.isTerminal())
	}

	ed := newAIDecoder(aiAnthropic, "")
	errFixture := "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}\n\n"
	_, err := ed.feed([]byte(errFixture))
	if err == nil || !ed.isTerminal() || err.Error() != "invalid x-api-key" {
		t.Errorf("anthropic error = %v terminal=%v", err, ed.isTerminal())
	}

	malformed := newAIDecoder(aiAnthropic, "")
	_, err = malformed.feed([]byte("data: {\"type\":\"content_block_delta\"\n\n"))
	if err == nil || !malformed.isTerminal() || err.Error() != "The provider returned malformed streaming data." {
		t.Errorf("anthropic malformed = %v terminal=%v", err, malformed.isTerminal())
	}
}

func TestAIToolDecoders(t *testing.T) {
	openaiFixture := "data: {\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"Checking \"}}]}\n\n" +
		"data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_1\"," +
		"\"type\":\"function\",\"function\":{\"name\":\"echo\",\"arguments\":\"{\\\"te\"}}]}}]}\n\n" +
		"data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":0," +
		"\"function\":{\"arguments\":\"xt\\\":\\\"hi\\\"}\"}}]}}]}\n\n" +
		"data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":1,\"id\":\"call_2\"," +
		"\"type\":\"function\",\"function\":{\"name\":\"fail\",\"arguments\":\"{\"}}]}}]}\n\n" +
		"data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":[{\"index\":1," +
		"\"function\":{\"arguments\":\"}\"}}]}}]}\n\n" +
		"data: [DONE]\n\n"
	openai := newAIDecoder(aiOpenAICompatible, "")
	var deltas []string
	for i := 0; i < len(openaiFixture); i += 5 {
		end := min(i+5, len(openaiFixture))
		got, err := openai.feed([]byte(openaiFixture[i:end]))
		if err != nil {
			t.Fatalf("openai tool feed: %v", err)
		}
		deltas = append(deltas, got...)
	}
	if !openai.isTerminal() || joinDeltas(deltas) != "Checking " {
		t.Errorf("openai tool deltas = %q terminal=%v", joinDeltas(deltas), openai.isTerminal())
	}
	calls := openai.toolCallsList()
	if len(calls) != 2 {
		t.Fatalf("openai tool calls = %#v", calls)
	}
	if calls[0].ID != "call_1" || calls[0].Name != "echo" || calls[0].ArgumentsJSON != `{"text":"hi"}` {
		t.Errorf("call 0 = %#v", calls[0])
	}
	if calls[1].ID != "call_2" || calls[1].Name != "fail" || calls[1].ArgumentsJSON != "{}" {
		t.Errorf("call 1 = %#v", calls[1])
	}

	anthropicFixture := "event: content_block_start\n" +
		"data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n" +
		"event: content_block_delta\n" +
		"data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Let me \"}}\n\n" +
		"event: content_block_stop\n" +
		"data: {\"type\":\"content_block_stop\",\"index\":0}\n\n" +
		"event: content_block_start\n" +
		"data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"tool_use\"," +
		"\"id\":\"toolu_1\",\"name\":\"echo\",\"input\":{}}}\n\n" +
		"event: content_block_delta\n" +
		"data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\"," +
		"\"partial_json\":\"{\\\"text\\\":\"}}\n\n" +
		"event: content_block_delta\n" +
		"data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\"," +
		"\"partial_json\":\"\\\"hi\\\"}\"}}\n\n" +
		"event: content_block_stop\n" +
		"data: {\"type\":\"content_block_stop\",\"index\":1}\n\n" +
		"event: content_block_start\n" +
		"data: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"tool_use\"," +
		"\"id\":\"toolu_2\",\"name\":\"bare\",\"input\":{}}}\n\n" +
		"event: content_block_delta\n" +
		"data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\"," +
		"\"partial_json\":\"{\"}}\n\n" +
		"event: content_block_delta\n" +
		"data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\"," +
		"\"partial_json\":\"}\"}}\n\n" +
		"event: message_stop\n" +
		"data: {\"type\":\"message_stop\"}\n\n"
	anthropic := newAIDecoder(aiAnthropic, "")
	var adeltas []string
	for i := 0; i < len(anthropicFixture); i += 9 {
		end := min(i+9, len(anthropicFixture))
		got, err := anthropic.feed([]byte(anthropicFixture[i:end]))
		if err != nil {
			t.Fatalf("anthropic tool feed: %v", err)
		}
		adeltas = append(adeltas, got...)
	}
	if !anthropic.isTerminal() || joinDeltas(adeltas) != "Let me " {
		t.Errorf("anthropic deltas = %q terminal=%v", joinDeltas(adeltas), anthropic.isTerminal())
	}
	acalls := anthropic.toolCallsList()
	if len(acalls) != 2 {
		t.Fatalf("anthropic tool calls = %#v", acalls)
	}
	if acalls[0].ID != "toolu_1" || acalls[0].Name != "echo" || acalls[0].ArgumentsJSON != `{"text":"hi"}` {
		t.Errorf("anthropic call 0 = %#v", acalls[0])
	}
	if acalls[1].ID != "toolu_2" || acalls[1].Name != "bare" || acalls[1].ArgumentsJSON != "{}" {
		t.Errorf("anthropic call 1 = %#v", acalls[1])
	}
}

func TestAIStatusDescription(t *testing.T) {
	cases := []struct {
		status           int
		retryAfter, body string
		secret, want     string
	}{
		{401, "", `{"error":{"message":"bad key sk-1234567890"}}`, "sk-1234567890",
			"API key rejected - check it in Settings.\n\nbad key [redacted]"},
		{429, "12", "", "", "Rate limit reached - retry after 12 seconds."},
		{429, "", "", "", "Rate limit reached - try again later."},
		{503, "", "", "", "The provider is temporarily unavailable (HTTP 503)."},
		{400, "", `{"error":"bad request"}`, "", "The provider rejected the model or request (HTTP 400).\n\nbad request"},
	}
	for _, c := range cases {
		if got := aiStatusDescription(c.status, c.retryAfter, c.body, c.secret); got != c.want {
			t.Errorf("statusDescription(%d) = %q, want %q", c.status, got, c.want)
		}
	}
}

func TestAIStreamOpenAI(t *testing.T) {
	saved := aiCurrentConfig()
	defer aiConfigure(saved)
	var gotAuth, gotUA, gotBody string
	var mu sync.Mutex
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/chat/completions" {
			http.NotFound(w, r)
			return
		}
		body, _ := io.ReadAll(r.Body)
		mu.Lock()
		gotAuth = r.Header.Get("Authorization")
		gotUA = r.Header.Get("User-Agent")
		gotBody = string(body)
		mu.Unlock()
		w.Header().Set("Content-Type", "text/event-stream")
		fl := w.(http.Flusher)
		for _, part := range []string{
			"data: {\"choices\":[{\"delta\":{\"content\":\"Hel\"}}]}\n\n",
			"data: {\"choices\":[{\"delta\":{\"content\":\"lo\",\"tool_calls\":[{\"index\":0,\"id\":\"c1\",\"function\":{\"name\":\"echo\",\"arguments\":\"{\\\"text\\\":\\\"hi\\\"}\"}}]}}]}\n\n",
			"data: [DONE]\n\n",
		} {
			_, _ = w.Write([]byte(part))
			fl.Flush()
		}
	}))
	defer srv.Close()
	aiConfigure(aiConfig{Enabled: true, Provider: aiOpenAICompatible, Model: "test-model", BaseURL: srv.URL, APIKey: "sk-test-123456"})
	var mu2 sync.Mutex
	var deltas []string
	done := make(chan string, 1)
	h := aiStream(aiRequest{Messages: []aiMessage{{Role: "user", Text: "hi"}}}, func(d string) {
		mu2.Lock()
		deltas = append(deltas, d)
		mu2.Unlock()
	}, func(err string) { done <- err })
	select {
	case err := <-done:
		if err != "" {
			t.Fatalf("stream error: %q", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("stream timed out")
	}
	mu2.Lock()
	joined := joinDeltas(deltas)
	mu2.Unlock()
	if joined != "Hello" {
		t.Errorf("deltas = %q", joined)
	}
	mu.Lock()
	if gotAuth != "Bearer sk-test-123456" || gotUA != aiUserAgent || !strings.Contains(gotBody, `"model":"test-model"`) {
		t.Errorf("request auth=%q ua=%q body=%s", gotAuth, gotUA, gotBody)
	}
	mu.Unlock()
	calls := h.collectedToolCalls()
	if len(calls) != 1 || calls[0].ID != "c1" || calls[0].Name != "echo" || calls[0].ArgumentsJSON != `{"text":"hi"}` {
		t.Errorf("tool calls = %#v", calls)
	}
}

func TestAIStreamAnthropicAndErrors(t *testing.T) {
	saved := aiCurrentConfig()
	defer aiConfigure(saved)

	// Non-200 response maps to the status description and redacts the key.
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/v1/messages" {
			http.NotFound(w, r)
			return
		}
		if r.Header.Get("x-api-key") != "sk-ant-secret-999" || r.Header.Get("anthropic-version") != "2023-06-01" {
			t.Errorf("anthropic headers = %v", r.Header)
		}
		w.Header().Set("Retry-After", "7")
		w.WriteHeader(429)
		_, _ = w.Write([]byte(`{"error":{"message":"too fast for sk-ant-secret-999"}}`))
	}))
	defer srv.Close()
	aiConfigure(aiConfig{Enabled: true, Provider: aiAnthropic, Model: "claude-test", BaseURL: srv.URL, APIKey: "sk-ant-secret-999"})
	done := make(chan string, 1)
	aiStream(aiRequest{Messages: []aiMessage{{Role: "user", Text: "hi"}}}, nil, func(err string) { done <- err })
	select {
	case err := <-done:
		want := "Rate limit reached - retry after 7 seconds.\n\ntoo fast for [redacted]"
		if err != want {
			t.Errorf("error = %q, want %q", err, want)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("stream timed out")
	}

	// Disabled AI fails fast without touching the network.
	aiConfigure(aiConfig{Enabled: false})
	done2 := make(chan string, 1)
	aiStream(aiRequest{Messages: []aiMessage{{Role: "user", Text: "hi"}}}, nil, func(err string) { done2 <- err })
	select {
	case err := <-done2:
		if !strings.Contains(err, "AI is turned off") {
			t.Errorf("disabled error = %q", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("disabled stream timed out")
	}

	// Missing model fails cleanly.
	aiConfigure(aiConfig{Enabled: true, Provider: aiOpenAICompatible, BaseURL: srv.URL})
	done3 := make(chan string, 1)
	aiStream(aiRequest{}, nil, func(err string) { done3 <- err })
	select {
	case err := <-done3:
		if !strings.Contains(err, "No AI model is set") {
			t.Errorf("missing model error = %q", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("missing model stream timed out")
	}
}

func TestAIStreamCancel(t *testing.T) {
	saved := aiCurrentConfig()
	defer aiConfigure(saved)
	started := make(chan struct{})
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "text/event-stream")
		fl := w.(http.Flusher)
		_, _ = w.Write([]byte("data: {\"choices\":[{\"delta\":{\"content\":\"one\"}}]}\n\n"))
		fl.Flush()
		close(started)
		<-r.Context().Done()
	}))
	defer srv.Close()
	aiConfigure(aiConfig{Enabled: true, Provider: aiOpenAICompatible, Model: "m", BaseURL: srv.URL})
	first := make(chan string, 1)
	done := make(chan string, 1)
	h := aiStream(aiRequest{Messages: []aiMessage{{Role: "user", Text: "hi"}}}, func(d string) {
		select {
		case first <- d:
		default:
		}
	}, func(err string) { done <- err })
	select {
	case <-started:
	case <-time.After(5 * time.Second):
		t.Fatal("server never started streaming")
	}
	h.cancel()
	select {
	case err := <-done:
		if err != aiCancelled {
			t.Errorf("cancel error = %q, want %q", err, aiCancelled)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("cancelled stream did not finish")
	}
}
