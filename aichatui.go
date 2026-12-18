// AI Chat window: conversation sidebar, Markdown transcript, approval-gated
// MCP tool calling and MCP tools opt-in popover.
package main

import (
	"fmt"
	"os"
	"sort"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"

	"github.com/egoist/mygo"
	st "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
	"github.com/egoist/mygo/ui/markdown"
)

const maxChatToolRounds = 8

type chatListItem struct {
	ID    string
	Title string
}

type chatUIMessage struct {
	key   string
	role  string // user, assistant, tool
	label string
	text  *ui.Signal[string]
	done  *ui.Signal[bool]
	mono  bool
}

type aiChatToolBinding struct {
	aiName      string
	mcpName     string
	serverIndex int
	serverName  string
}

type aiChatToolSession struct {
	mu      sync.Mutex
	servers []mcpServer
	manager *mcpManager
}

func newAIChatToolSession(servers []mcpServer) *aiChatToolSession {
	return &aiChatToolSession{servers: servers}
}

func (t *aiChatToolSession) connectAndList(indices []int) ([]aiTool, []aiChatToolBinding, string) {
	t.mu.Lock()
	defer t.mu.Unlock()
	if t.manager == nil {
		t.manager = newMCPManager(t.servers)
	}
	var tools []aiTool
	var bindings []aiChatToolBinding
	warning := ""
	addWarning := func(line string) {
		if warning != "" {
			warning += "\n"
		}
		warning += line
	}
	used := map[string]bool{}
	for _, index := range indices {
		if index < 0 || index >= len(t.servers) {
			continue
		}
		if err := t.manager.connect(index); err != nil {
			addWarning(fmt.Sprintf("Could not use MCP server %q: %v", t.servers[index].Name, err))
			continue
		}
		list, err := t.manager.listTools(index)
		if err != nil {
			addWarning(fmt.Sprintf("Could not list tools of %q: %v", t.servers[index].Name, err))
			continue
		}
		for _, tool := range list {
			alias := chatToolAlias(t.servers[index].Slug, tool.Name, used)
			tools = append(tools, aiTool{Name: alias, Description: tool.Description, ParametersJSON: tool.InputSchema})
			bindings = append(bindings, aiChatToolBinding{
				aiName: alias, mcpName: tool.Name, serverIndex: index, serverName: t.servers[index].Name,
			})
		}
	}
	return tools, bindings, warning
}

func (t *aiChatToolSession) call(binding aiChatToolBinding, args string) (mcpToolOutput, error) {
	t.mu.Lock()
	defer t.mu.Unlock()
	if t.manager == nil {
		return mcpToolOutput{}, fmt.Errorf("The tool server is not running.")
	}
	return t.manager.callTool(binding.serverIndex, binding.mcpName, args)
}

func (t *aiChatToolSession) close() {
	t.mu.Lock()
	defer t.mu.Unlock()
	if t.manager != nil {
		t.manager.disconnectAll()
		t.manager = nil
	}
}

// chatToolAlias sanitizes a tool name to the provider-safe mcp__<slug>__name
// form (<=64 bytes, unique within a request).
func chatToolAlias(slug, name string, used map[string]bool) string {
	var sb strings.Builder
	sb.WriteString("mcp__")
	sb.WriteString(slug)
	sb.WriteString("__")
	for i := 0; i < len(name); i++ {
		c := name[i]
		ok := (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'
		if ok {
			sb.WriteByte(c)
		} else {
			sb.WriteByte('_')
		}
	}
	base := sb.String()
	if len(base) > 64 {
		base = base[:64]
	}
	alias := base
	for suffix := 2; used[alias]; suffix++ {
		tail := "_" + strconv.Itoa(suffix)
		keep := len(base)
		if keep > 64-len(tail) {
			keep = 64 - len(tail)
		}
		if keep < 0 {
			keep = 0
		}
		alias = base[:keep] + tail
	}
	used[alias] = true
	return alias
}

type aiChatState struct {
	l            *launcher
	win          *mygo.Window
	c            *ui.Context
	settingsPath string
	chatsDir     string
	mcpPath      string

	chats   []chatConversation
	current chatConversation
	active  int

	chatItems       *ui.Signal[[]chatListItem]
	selected        *ui.Signal[string]
	msgs            *ui.Signal[[]*chatUIMessage]
	composer        *ui.Signal[string]
	approvalText    *ui.Signal[string]
	approvalVisible *ui.Signal[bool]
	toolsOpen       *ui.Signal[bool]
	toolsLabel      *ui.Memo[string]
	serverToggles   map[string]*ui.Signal[bool]
	md              markdown.Options
	list            *ui.ListElement[*chatUIMessage, string]
	streamUIMsg     *chatUIMessage
	loading         bool

	stream           *aiStreamHandle
	generation       uint64
	preparing        bool
	awaitingApproval bool
	toolRunning      bool
	approvalCall     aiToolCall
	mcpServers       []mcpServer
	toolSession      *aiChatToolSession
	aiTools          []aiTool
	toolBindings     []aiChatToolBinding
	pendingCalls     []aiToolCall
	pendingIndex     int
	toolRound        int
	alwaysAllowed    map[string]map[string]bool
	closed           atomic.Bool
}

var activeAIChat *aiChatState

// chatServerToolsEnabled reads [MCP] tools.<slug> from the settings.go cache.
func chatServerToolsEnabled(slug string) bool {
	return mcpSettingEnabled(settingString("MCP", mcptoolsSettingKey(slug), ""))
}

func setChatServerToolsEnabled(slug string, on bool) {
	value := "0"
	if on {
		value = "1"
	}
	_ = setSetting("MCP", mcptoolsSettingKey(slug), value)
}

func chatServerToolsEnabledFile(settingsPath, slug string) bool {
	if settingsPath == "" {
		return false
	}
	data, err := os.ReadFile(settingsPath)
	if err != nil {
		return false
	}
	return mcpServerToolsEnabled(strings.Split(decodeSettingsText(data), "\n"), slug)
}

func setChatServerToolsEnabledFile(settingsPath, slug string, on bool) {
	if settingsPath == "" {
		return
	}
	var text string
	if data, err := os.ReadFile(settingsPath); err == nil {
		text = decodeSettingsText(data)
	}
	value := "0"
	if on {
		value = "1"
	}
	lines := splitIniLines(text)
	iniSetSectionKey(&lines, "MCP", mcptoolsSettingKey(slug), value)
	_ = writeFileAtomic(settingsPath, []byte(joinIniLines(lines)))
}

func openAIChat(l *launcher) {
	if activeAIChat != nil && activeAIChat.win != nil && !activeAIChat.win.IsDestroyed() {
		activeAIChat.win.Show()
		activeAIChat.win.Focus()
		return
	}
	aiEnsureRuntime(l)
	s := newAIChatState(l)
	activeAIChat = s
	s.win = mygo.NewWindow(mygo.WindowOptions{
		Title:           "NanoCast AI Chat",
		Width:           860,
		Height:          600,
		MinWidth:        560,
		MinHeight:       360,
		BackgroundColor: "#1f1f1f",
		Content:         ui.View(s.chatView),
	})
	win := s.win
	win.OnClose(func(e *mygo.CloseEvent) { s.shutdown() })
}

func newAIChatState(l *launcher) *aiChatState {
	settingsPath, _, chatsDir, mcpPath := aiRuntime()
	s := &aiChatState{
		l:               l,
		settingsPath:    settingsPath,
		chatsDir:        chatsDir,
		mcpPath:         mcpPath,
		active:          -1,
		chatItems:       ui.NewSignalFunc[[]chatListItem](nil, nil),
		selected:        ui.NewSignal(""),
		msgs:            ui.NewSignalFunc[[]*chatUIMessage](nil, nil),
		composer:        ui.NewSignal(""),
		approvalText:    ui.NewSignal(""),
		approvalVisible: ui.NewSignal(false),
		toolsOpen:       ui.NewSignal(false),
		serverToggles:   map[string]*ui.Signal[bool]{},
		alwaysAllowed:   map[string]map[string]bool{},
		md:              markdown.Options{PreserveLineBreaks: true},
	}
	s.chats = listConversations(s.chatsDir)
	if len(s.chats) > 0 {
		s.current = s.chats[0]
		s.active = 0
	}
	s.mcpServers = mcpLoadConfigFile(s.mcpPath)
	for _, srv := range s.mcpServers {
		if !srv.Enabled {
			continue
		}
		s.serverToggles[srv.Slug] = ui.NewSignal(chatServerToolsEnabled(srv.Slug))
	}
	s.toolsLabel = ui.NewMemo(func() string {
		count := 0
		for _, sig := range s.serverToggles {
			if sig.Get() {
				count++
			}
		}
		if count > 0 {
			return fmt.Sprintf("MCP Tools (%d)", count)
		}
		return "MCP Tools"
	})
	s.rebuildChatList()
	s.rebuildMessages()
	s.selected.Set(s.current.ID)
	return s
}

func (s *aiChatState) shutdown() {
	if s.closed.Swap(true) {
		return
	}
	s.interruptCurrent()
	if s.current.ID != "" {
		s.saveCurrent()
	}
	if s.toolSession != nil {
		s.toolSession.close()
		s.toolSession = nil
	}
	if activeAIChat == s {
		activeAIChat = nil
	}
}

func (s *aiChatState) post(fn func()) {
	if s.c == nil {
		return
	}
	s.c.Post(func() {
		if !s.closed.Load() {
			fn()
		}
	})
}

var (
	chatMutedStyle = st.Of(st.FontSize(12), st.TextColor(st.Palette.TextMuted))
	chatLabelStyle = st.Of(st.FontSize(12), st.FontWeight(st.Semibold), st.TextColor(st.Palette.TextMuted))
)

func (s *aiChatState) chatView() {
	c := ui.Current()
	s.c = c
	ncApplyDarkTheme(c)
	ui.Watch(s.selected.Get, func(id, _ string) {
		if s.loading || id == s.current.ID {
			return
		}
		s.selectChat(id)
	})
	ui.Row().Style(st.Of(st.Width(st.Fill), st.Height(st.Fill), st.Direction(st.Horizontal))).Children(func() {
		ui.Column().Style(st.Of(st.Width(224), st.NoShrink(true), st.Background(st.Palette.Surface), st.Padding(12), st.Gap(8))).Children(func() {
			ui.Row().Style(st.Of(st.Direction(st.Horizontal), st.Gap(8))).Children(func() {
				ui.PrimaryButton("New Chat").OnClick(s.newChat)
				ui.Button("Delete").OnClick(s.deleteChat)
			})
			ui.Sidebar(s.selected, func() {
				ui.For(s.chatItems, func(it chatListItem) string { return it.ID }, func(it chatListItem) {
					ui.SidebarItem(it.ID, nil, it.Title)
				})
			}).Style(st.Of(st.Grow(1))).Label("Chats")
			btn := ui.Button(s.toolsLabel).Tooltip("Choose MCP servers to offer to AI chat")
			btn.OnClick(func() { s.toolsOpen.Set(!s.toolsOpen.Peek()) })
			ui.Popover(btn, s.toolsOpen, func(panel ui.Element) {
				s.toolsPopover(panel)
			})
		})
		ui.Column().Style(st.Of(st.Grow(1), st.MinWidth(0), st.Padding(16), st.Gap(10))).Children(func() {
			ui.Column().Style(st.Of(st.Grow(1), st.MinHeight(0))).Children(func() {
				ui.Show(func() bool { return len(s.msgs.Get()) == 0 }, func() {
					ui.Column().Style(st.Of(st.Grow(1), st.Align(st.Center), st.Justify(st.Center))).Children(func() {
						ui.Text("Start a conversation. Type a message below and press Enter.").Style(chatMutedStyle)
					})
				}, func() {
					s.list = ui.List(s.msgs, func(m *chatUIMessage) string { return m.key }, func(m *chatUIMessage, _ ui.ListRow) {
						s.messageRow(m)
					}).RowStyle(st.Of(st.Width(st.Fill), st.Padding(10, 4))).Style(st.Of(st.Grow(1)))
				})
			})
			ui.Show(s.approvalVisible, func() {
				ui.Column().Style(st.Of(st.Width(st.Fill), st.Background(st.Palette.Surface), st.Radius(8), st.Padding(10), st.Gap(8))).Children(func() {
					ui.Text(s.approvalText).Style(st.Of(st.FontSize(13), st.Wrap(true)))
					ui.Row().Style(st.Of(st.Direction(st.Horizontal), st.Gap(8))).Children(func() {
						ui.PrimaryButton("Allow once").OnClick(func() { s.respondApproval(0) })
						ui.Button("Always allow in chat").OnClick(func() { s.respondApproval(1) })
						ui.Button("Deny").OnClick(func() { s.respondApproval(2) })
					})
				})
			})
			ui.Row().Style(st.Of(st.Direction(st.Horizontal), st.Gap(8), st.Align(st.Center))).Children(func() {
				in := ui.TextInput(s.composer).Placeholder("Type a message, Enter to send...").OnSubmit(s.sendMessage).Label("Message")
				in.Style(st.Of(st.Grow(1), st.Padding(8, 10)))
				in.Focus()
				ui.PrimaryButton("Send").OnClick(s.sendMessage)
			})
		})
	})
}

func (s *aiChatState) messageRow(m *chatUIMessage) {
	ui.Column().Style(st.Of(st.Width(st.Fill), st.Gap(4))).Children(func() {
		ui.Text(m.label).Style(chatLabelStyle)
		if m.role == "assistant" {
			markdown.Stream(m.text, m.done, &s.md)
			return
		}
		body := st.Of(st.Width(st.Fill), st.Wrap(true), st.FontSize(14))
		if m.mono {
			body = st.Of(body, st.Font("Consolas"), st.FontSize(13), st.TextColor(st.Palette.TextMuted))
		}
		ui.Text(m.text).Selectable().Style(body)
	})
}

func (s *aiChatState) toolsPopover(panel ui.Element) {
	panel.Style(st.Of(st.Padding(8), st.Gap(4)))
	shown := 0
	for _, srv := range s.mcpServers {
		if !srv.Enabled {
			continue
		}
		srv := srv
		toggle := s.serverToggles[srv.Slug]
		if toggle == nil {
			toggle = ui.NewSignal(false)
			s.serverToggles[srv.Slug] = toggle
		}
		ui.Button(func() string {
			if toggle.Get() {
				return "✓ " + srv.Name
			}
			return "   " + srv.Name
		}).Style(st.Of(st.Justify(st.Start), st.Background(st.Transparent), st.Width(st.Fill))).OnClick(func() {
			on := !toggle.Peek()
			toggle.Set(on)
			setChatServerToolsEnabled(srv.Slug, on)
			s.toolsOpen.Set(false)
		})
		shown++
	}
	if shown == 0 {
		ui.Text("No MCP servers in mcp.json").Style(chatMutedStyle)
	}
}

func (s *aiChatState) rebuildChatList() {
	items := make([]chatListItem, 0, len(s.chats))
	for _, c := range s.chats {
		items = append(items, chatListItem{ID: c.ID, Title: displayChatTitle(c)})
	}
	s.chatItems.Set(items)
}

func (s *aiChatState) rebuildMessages() {
	uiMsgs := make([]*chatUIMessage, 0, len(s.current.Messages))
	s.streamUIMsg = nil
	for i, m := range s.current.Messages {
		role := m.Role
		label := "You"
		text := m.Text
		mono := false
		switch role {
		case "tool":
			if m.ToolError {
				label = "Tool error"
			} else {
				label = "Tool result"
			}
			if text == "" {
				text = "(empty result)"
			} else {
				text = compactPreview(text, 400)
			}
			mono = true
		case "assistant":
			label = "AI"
			if len(m.ToolCalls) > 0 {
				if text != "" {
					text += "\n"
				}
				var parts []string
				for _, call := range m.ToolCalls {
					parts = append(parts, "[Tool] "+call.Name+"("+compactPreview(call.ArgumentsJSON, 160)+")")
				}
				text += strings.Join(parts, "\n")
			}
		}
		done := m.State != "streaming"
		um := &chatUIMessage{
			key: strconv.Itoa(i), role: role, label: label,
			text: ui.NewSignal(text), done: ui.NewSignal(done), mono: mono,
		}
		uiMsgs = append(uiMsgs, um)
		if role == "assistant" && !done {
			s.streamUIMsg = um
		}
	}
	s.msgs.Set(uiMsgs)
	s.follow()
}

func (s *aiChatState) follow() {
	if s.list == nil || !s.list.Valid() {
		return
	}
	n := len(s.msgs.Peek())
	if n == 0 {
		return
	}
	if _, last := s.list.Visible(); last >= n-1 {
		s.list.ScrollToEnd()
	}
}

func (s *aiChatState) syncCurrentIntoChats() {
	if s.current.ID == "" {
		return
	}
	found := false
	for i := range s.chats {
		if s.chats[i].ID == s.current.ID {
			s.chats[i] = s.current
			found = true
			break
		}
	}
	if !found {
		s.chats = append(s.chats, s.current)
	}
	sort.Slice(s.chats, func(i, j int) bool {
		if s.chats[i].Updated != s.chats[j].Updated {
			return s.chats[i].Updated > s.chats[j].Updated
		}
		return s.chats[i].ID > s.chats[j].ID
	})
	for i := range s.chats {
		if s.chats[i].ID == s.current.ID {
			s.active = i
			break
		}
	}
}

func (s *aiChatState) saveCurrent() {
	if s.current.ID == "" {
		return
	}
	s.current.Updated = chatNowSeconds()
	saveConversation(s.chatsDir, s.current)
	s.syncCurrentIntoChats()
}

func (s *aiChatState) cancelStream() {
	if s.stream != nil {
		s.stream.cancel()
		s.stream = nil
	}
	s.generation++
}

func (s *aiChatState) interruptCurrent() {
	s.cancelStream()
	if len(s.current.Messages) > 0 && s.current.Messages[len(s.current.Messages)-1].State == "streaming" {
		last := &s.current.Messages[len(s.current.Messages)-1]
		last.State = "failed"
		if last.Text == "" {
			last.Text = "Response interrupted."
		}
	}
	for i := s.pendingIndex; i < len(s.pendingCalls); i++ {
		call := s.pendingCalls[i]
		s.current.Messages = append(s.current.Messages, chatMessage{
			Role: "tool", Text: "Cancelled by the user.", State: "complete",
			ToolCallID: call.ID, ToolName: call.Name, ToolError: true,
		})
	}
	s.clearToolFlow()
}

func (s *aiChatState) clearToolFlow() {
	s.preparing = false
	s.toolRunning = false
	s.pendingCalls = nil
	s.pendingIndex = 0
	s.toolRound = 0
	s.hideApproval()
}

func (s *aiChatState) leaveCurrent() {
	s.interruptCurrent()
	if s.current.ID != "" {
		s.saveCurrent()
	}
}

func (s *aiChatState) startStream(request aiRequest) {
	s.cancelStream()
	gen := s.generation
	s.stream = aiStream(request, func(delta string) {
		s.post(func() {
			if gen == s.generation {
				s.onDelta(delta)
			}
		})
	}, func(errText string) {
		s.post(func() {
			if gen == s.generation {
				s.onDone(errText)
			}
		})
	})
}

func (s *aiChatState) onDelta(delta string) {
	if len(s.current.Messages) == 0 {
		return
	}
	last := &s.current.Messages[len(s.current.Messages)-1]
	if last.State != "streaming" {
		return
	}
	last.Text += delta
	if s.streamUIMsg != nil {
		s.streamUIMsg.text.Set(last.Text)
	}
	s.follow()
}

func (s *aiChatState) onDone(errText string) {
	if s.stream == nil {
		return
	}
	calls := s.stream.collectedToolCalls()
	s.stream = nil
	continueWithTools := false
	if len(s.current.Messages) > 0 {
		last := &s.current.Messages[len(s.current.Messages)-1]
		if last.State == "streaming" {
			if errText == "" {
				if len(calls) > 0 && s.toolRound < maxChatToolRounds {
					last.State = "complete"
					for _, call := range calls {
						last.ToolCalls = append(last.ToolCalls, chatToolCall{ID: call.ID, Name: call.Name, ArgumentsJSON: call.ArgumentsJSON})
					}
					continueWithTools = true
				} else if len(calls) > 0 {
					last.State = "failed"
					if last.Text != "" {
						last.Text += "\n\n"
					}
					last.Text += fmt.Sprintf("Stopped after %d tool rounds.", maxChatToolRounds)
				} else {
					last.State = "complete"
				}
			} else if errText == aiCancelled {
				last.State = "failed"
				if last.Text == "" {
					last.Text = "Response interrupted."
				}
			} else {
				last.State = "failed"
				if last.Text != "" {
					last.Text += "\n\n"
				}
				last.Text += errText
			}
		}
	}
	s.saveCurrent()
	s.rebuildChatList()
	s.rebuildMessages()
	if continueWithTools {
		s.toolRound++
		s.pendingCalls = calls
		s.pendingIndex = 0
		s.advanceToolCalls()
	}
}

func (s *aiChatState) buildRequest() aiRequest {
	request := aiRequest{Tools: s.aiTools}
	for _, m := range s.current.Messages {
		switch m.Role {
		case "user":
			if m.Text == "" {
				continue
			}
			request.Messages = append(request.Messages, aiMessage{Role: "user", Text: m.Text})
		case "assistant":
			if m.State != "complete" {
				continue
			}
			if m.Text == "" && len(m.ToolCalls) == 0 {
				continue
			}
			out := aiMessage{Role: "assistant", Text: m.Text}
			for _, call := range m.ToolCalls {
				out.ToolCalls = append(out.ToolCalls, aiToolCall{ID: call.ID, Name: call.Name, ArgumentsJSON: call.ArgumentsJSON})
			}
			request.Messages = append(request.Messages, out)
		case "tool":
			if m.State != "complete" || m.ToolCallID == "" {
				continue
			}
			request.Messages = append(request.Messages, aiMessage{
				Role: "tool", Text: m.Text, ToolCallID: m.ToolCallID, ToolError: m.ToolError,
			})
		}
	}
	return request
}

func (s *aiChatState) findBinding(aiName string) *aiChatToolBinding {
	for i := range s.toolBindings {
		if s.toolBindings[i].aiName == aiName {
			return &s.toolBindings[i]
		}
	}
	return nil
}

func (s *aiChatState) appendToolResult(call aiToolCall, content string, isError bool) {
	s.current.Messages = append(s.current.Messages, chatMessage{
		Role: "tool", Text: content, State: "complete",
		ToolCallID: call.ID, ToolName: call.Name, ToolError: isError,
	})
	s.pendingIndex++
	s.saveCurrent()
	s.rebuildChatList()
	s.rebuildMessages()
}

func (s *aiChatState) hideApproval() {
	s.awaitingApproval = false
	s.approvalVisible.Set(false)
}

func (s *aiChatState) showApproval(call aiToolCall, binding aiChatToolBinding) {
	s.awaitingApproval = true
	s.approvalCall = call
	s.approvalText.Set(fmt.Sprintf("Allow tool %s (%s)? %s", binding.mcpName, binding.serverName,
		compactPreview(call.ArgumentsJSON, 120)))
	s.approvalVisible.Set(true)
}

func (s *aiChatState) advanceToolCalls() {
	for s.pendingIndex < len(s.pendingCalls) {
		call := s.pendingCalls[s.pendingIndex]
		binding := s.findBinding(call.Name)
		if binding == nil {
			s.appendToolResult(call, "Unknown tool: "+call.Name, true)
			continue
		}
		if s.alwaysAllowed[s.current.ID][call.Name] {
			s.executeTool(call, *binding)
			return
		}
		s.showApproval(call, *binding)
		return
	}
	s.pendingCalls = nil
	s.pendingIndex = 0
	s.startNextRequest()
}

func (s *aiChatState) startNextRequest() {
	s.current.Messages = append(s.current.Messages, chatMessage{Role: "assistant", State: "streaming"})
	s.saveCurrent()
	s.rebuildChatList()
	s.rebuildMessages()
	s.startStream(s.buildRequest())
}

func (s *aiChatState) executeTool(call aiToolCall, binding aiChatToolBinding) {
	s.hideApproval()
	session := s.toolSession
	if session == nil {
		s.appendToolResult(call, "The tool server is not running.", true)
		s.advanceToolCalls()
		return
	}
	s.toolRunning = true
	gen := s.generation
	args := call.ArgumentsJSON
	go func() {
		out, err := session.call(binding, args)
		content, isError := out.Content, out.IsError
		if err != nil {
			content = err.Error()
			if content == "" {
				content = "The tool failed."
			}
			isError = true
		}
		s.post(func() {
			if gen != s.generation || !s.toolRunning {
				return
			}
			s.toolRunning = false
			s.appendToolResult(call, content, isError)
			s.advanceToolCalls()
		})
	}()
}

func (s *aiChatState) respondApproval(action int) {
	if !s.awaitingApproval || s.pendingIndex >= len(s.pendingCalls) {
		return
	}
	call := s.pendingCalls[s.pendingIndex]
	s.hideApproval()
	if action == 2 {
		s.appendToolResult(call, "Denied by the user.", true)
		s.advanceToolCalls()
		return
	}
	if action == 1 {
		if s.alwaysAllowed[s.current.ID] == nil {
			s.alwaysAllowed[s.current.ID] = map[string]bool{}
		}
		s.alwaysAllowed[s.current.ID][call.Name] = true
	}
	binding := s.findBinding(call.Name)
	if binding == nil {
		s.appendToolResult(call, "Unknown tool: "+call.Name, true)
		s.advanceToolCalls()
		return
	}
	s.executeTool(call, *binding)
}

func (s *aiChatState) onToolsReady(gen uint64, tools []aiTool, bindings []aiChatToolBinding, warning string) {
	if gen != s.generation || !s.preparing {
		return
	}
	s.preparing = false
	s.aiTools = tools
	s.toolBindings = bindings
	if warning != "" {
		notice := chatMessage{Role: "tool", Text: warning, State: "failed", ToolName: "MCP", ToolError: true}
		at := len(s.current.Messages)
		if at > 0 && s.current.Messages[at-1].State == "streaming" {
			at--
		}
		s.current.Messages = append(s.current.Messages, chatMessage{})
		copy(s.current.Messages[at+1:], s.current.Messages[at:])
		s.current.Messages[at] = notice
		s.saveCurrent()
		s.rebuildChatList()
		s.rebuildMessages()
	}
	s.startStream(s.buildRequest())
}

func (s *aiChatState) sendMessage() {
	if s.stream != nil || s.preparing || s.awaitingApproval || s.toolRunning {
		return
	}
	text := strings.TrimSpace(s.composer.Peek())
	if text == "" {
		return
	}
	if s.current.ID == "" {
		s.current = chatConversation{}
		s.current.ID = newChatID()
		s.current.Created = chatNowSeconds()
		s.current.Updated = s.current.Created
	}
	if s.current.Title == "" {
		s.current.Title = titleFrom(text)
	}
	s.current.Messages = append(s.current.Messages, chatMessage{Role: "user", Text: text, State: "complete"})
	s.current.Messages = append(s.current.Messages, chatMessage{Role: "assistant", State: "streaming"})
	s.pendingCalls = nil
	s.pendingIndex = 0
	s.toolRound = 0
	s.aiTools = nil
	s.toolBindings = nil
	s.saveCurrent()
	s.composer.Set("")
	s.rebuildChatList()
	s.rebuildMessages()
	var enabled []int
	for i, srv := range s.mcpServers {
		if srv.Enabled && chatServerToolsEnabled(srv.Slug) {
			enabled = append(enabled, i)
		}
	}
	if len(enabled) > 0 {
		if s.toolSession == nil {
			s.toolSession = newAIChatToolSession(s.mcpServers)
		}
		s.preparing = true
		gen := s.generation
		session := s.toolSession
		go func() {
			tools, bindings, warning := session.connectAndList(enabled)
			s.post(func() { s.onToolsReady(gen, tools, bindings, warning) })
		}()
	} else {
		if s.toolSession != nil {
			s.toolSession.close()
			s.toolSession = nil
		}
		s.startStream(s.buildRequest())
	}
}

func (s *aiChatState) newChat() {
	s.leaveCurrent()
	s.current = chatConversation{}
	s.active = -1
	s.composer.Set("")
	s.selected.Set("")
	s.rebuildChatList()
	s.rebuildMessages()
}

func (s *aiChatState) selectChat(id string) {
	if id == "" || id == s.current.ID {
		return
	}
	s.leaveCurrent()
	found := -1
	for i := range s.chats {
		if s.chats[i].ID == id {
			found = i
			break
		}
	}
	if found < 0 {
		return
	}
	s.current = s.chats[found]
	s.active = found
	s.composer.Set("")
	s.rebuildChatList()
	s.rebuildMessages()
}

func (s *aiChatState) deleteChat() {
	id := s.selected.Peek()
	if id == "" {
		return
	}
	idx := -1
	for i := range s.chats {
		if s.chats[i].ID == id {
			idx = i
			break
		}
	}
	if idx < 0 {
		return
	}
	title := displayChatTitle(s.chats[idx])
	res, err := mygo.Dialog.Message(mygo.MessageOptions{
		Type:               mygo.MessageWarning,
		Title:              "NanoCast AI Chat",
		Message:            fmt.Sprintf("Delete %q?", title),
		Buttons:            []string{"Delete", "Cancel"},
		DefaultButton:      1,
		CancelButton:       1,
		DestructiveButtons: []int{0},
	})
	if err != nil || res.Button != 0 {
		return
	}
	wasCurrent := s.current.ID == id
	if wasCurrent {
		s.interruptCurrent()
	}
	deleteConversation(s.chatsDir, id)
	delete(s.alwaysAllowed, id)
	s.chats = append(s.chats[:idx], s.chats[idx+1:]...)
	if wasCurrent {
		s.current = chatConversation{}
		s.active = -1
		if len(s.chats) > 0 {
			s.current = s.chats[0]
			s.active = 0
		}
	} else {
		s.active = -1
		for i := range s.chats {
			if s.chats[i].ID == s.current.ID {
				s.active = i
				break
			}
		}
	}
	s.composer.Set("")
	s.rebuildChatList()
	s.rebuildMessages()
	s.selected.Set(s.current.ID)
}
