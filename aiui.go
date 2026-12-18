// AI feature glue: settings runtime, palette commands, the Ask Quick AI root
// row and screen, and the API key prompt window.
package main

import (
	"fmt"
	"path/filepath"
	"strings"
	"sync"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

var (
	sparklesIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3l1.9 5.1L19 10l-5.1 1.9L12 17l-1.9-5.1L5 10l5.1-1.9z"/><path d="M19 15l.8 2.2L22 18l-2.2.8L19 21l-.8-2.2L16 18l2.2-.8z"/></svg>`))
	chatIcon     = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 15a2 2 0 0 1-2 2H7l-4 4V5a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2z"/></svg>`))
	keyIcon      = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="7.5" cy="15.5" r="5.5"/><path d="m21 2-9.6 9.6"/><path d="m15.5 7.5 3 3L22 7l-3-3"/></svg>`))
)

// aiRuntime caches the paths and parsed settings for the launcher's config
// directory. Loaded once when commands are built (or lazily on first access).
type aiRuntimeInfo struct {
	mu           sync.Mutex
	dir          string
	settingsPath string
	keysPath     string
	chatsDir     string
	mcpPath      string
}

var aiRT aiRuntimeInfo

// ncApplyDarkTheme gives secondary windows the same look as the palette.
func ncApplyDarkTheme(c *ui.Context) {
	t := *ui.DarkTheme()
	t.Background = s.Hex("#1f1f1f")
	t.Surface = s.Hex("#2a2a2c")
	t.SurfaceHover = s.Hex("#333336")
	t.SurfacePressed = s.Hex("#3f3f42")
	t.Border = s.RGBA(255, 255, 255, 0.08)
	t.Text = s.Hex("#f5f5f5")
	t.TextMuted = s.Hex("#8e8e93")
	t.Accent = s.Hex("#6b8afd")
	t.AccentHover = s.Hex("#7d98ff")
	t.AccentPressed = s.Hex("#5a79ec")
	t.AccentText = s.Hex("#ffffff")
	t.Focus = s.Transparent
	t.Radius = 8
	t.FontSize = 14
	c.SetTheme(&t)
}

func aiRefreshRuntime(configDir string) {
	settingsPath := filepath.Join(configDir, "settings.ini")
	keysPath := filepath.Join(configDir, "ai-keys.bin")
	chatsDir := filepath.Join(configDir, "chats")
	text := ncReadText(settingsPath)
	var cfg aiConfig
	aiParseSettings(ncIniSectionLines(text, "AI"), &cfg)
	aiConfigure(cfg)
	aiLoadStoredKey(keysPath)
	aiRT.mu.Lock()
	aiRT.dir = configDir
	aiRT.settingsPath = settingsPath
	aiRT.keysPath = keysPath
	aiRT.chatsDir = chatsDir
	aiRT.mcpPath = mcpConfigPath(configDir)
	aiRT.mu.Unlock()
}

func aiEnsureRuntime(l *launcher) {
	aiRT.mu.Lock()
	dir := aiRT.dir
	aiRT.mu.Unlock()
	if dir == l.configDir && dir != "" {
		return
	}
	aiRefreshRuntime(l.configDir)
}

func aiRuntime() (settingsPath, keysPath, chatsDir, mcpPath string) {
	aiRT.mu.Lock()
	defer aiRT.mu.Unlock()
	return aiRT.settingsPath, aiRT.keysPath, aiRT.chatsDir, aiRT.mcpPath
}

func aiEnabled() bool { return aiCurrentConfig().Enabled }

func init() {
	registerFeature(feature{
		name:     "ai",
		commands: aiFeatureCommands,
		results:  aiFeatureResults,
	})
}

func aiFeatureCommands(l *launcher) []command {
	aiEnsureRuntime(l)
	if !aiEnabled() {
		return nil
	}
	return []command{
		{
			id: "nanocast:quick-ai", title: "Quick AI", keywords: "ask ai quick",
			icon: sparklesIcon, keepOpen: true,
			run: func() error { l.openQuickAI(""); return nil },
		},
		{
			id: "nanocast:ai-chat", title: "AI Chat", keywords: "chat assistant claude gpt",
			icon: chatIcon,
			run:  func() error { openAIChat(l); return nil },
		},
		{
			id: "nanocast:set-ai-api-key", title: "Set AI API Key", keywords: "api key token secret",
			icon: keyIcon,
			run:  func() error { promptAIAPIKey(l); return nil },
		},
	}
}

func aiFeatureResults(l *launcher, q string) []result {
	aiEnsureRuntime(l)
	if !aiEnabled() {
		return nil
	}
	question := strings.TrimSpace(q)
	if question == "" {
		return nil
	}
	return []result{{
		key:      "ai:ask-quick-ai",
		section:  fmt.Sprintf("Use %q with...", question),
		kind:     kindItem,
		title:    "Ask Quick AI",
		right:    "Quick AI",
		icon:     sparklesIcon,
		action:   "Ask Quick AI",
		keepOpen: true,
		run: func() error {
			l.openQuickAI(question)
			return nil
		},
	}}
}

// quickAITab is the palette Tab shortcut on the root screen.
func (l *launcher) quickAITab() {
	if l.topScreen() != nil {
		return
	}
	aiEnsureRuntime(l)
	if !aiEnabled() {
		return
	}
	q := strings.TrimSpace(l.query.Get())
	l.openQuickAI(q)
}

// ---- Quick AI state ------------------------------------------------------

type quickAIState struct {
	Question   string
	Answer     string
	Error      string
	Streaming  bool
	HasResult  bool
	Generation uint64
	stream     *aiStreamHandle
	tick       *ui.Signal[int]
}

var quickAI quickAIState

func quickAICancel() {
	if quickAI.stream != nil {
		quickAI.stream.cancel()
	}
	quickAI.stream = nil
	quickAI.Generation++
	quickAI.Streaming = false
}

func quickAIReset() {
	quickAICancel()
	quickAI.Question = ""
	quickAI.Answer = ""
	quickAI.Error = ""
	quickAI.HasResult = false
}

func quickAIStart(l *launcher, question string) {
	quickAICancel()
	quickAI.Question = question
	quickAI.Answer = ""
	quickAI.Error = ""
	quickAI.HasResult = false
	quickAI.Streaming = true
	gen := quickAI.Generation
	request := aiRequest{Messages: []aiMessage{{Role: "user", Text: question}}}
	quickAI.stream = aiStream(request, func(delta string) {
		if l.panel == nil {
			return
		}
		l.panel.Update(func() {
			if quickAIOnDelta(gen, delta) {
				quickAITickBump()
			}
		})
	}, func(errText string) {
		if l.panel == nil {
			return
		}
		l.panel.Update(func() {
			if quickAIOnDone(gen, errText) {
				quickAITickBump()
			}
		})
	})
}

func quickAIOnDelta(generation uint64, delta string) bool {
	if generation != quickAI.Generation || !quickAI.Streaming {
		return false
	}
	quickAI.Answer += delta
	return true
}

func quickAIOnDone(generation uint64, errText string) bool {
	if generation != quickAI.Generation {
		return false
	}
	quickAI.Streaming = false
	quickAI.HasResult = true
	quickAI.stream = nil
	if errText != "" && errText != aiCancelled {
		quickAI.Error = errText
	} else if errText == aiCancelled && quickAI.Answer == "" {
		quickAI.Error = "Stopped."
	}
	return true
}

func quickAITickBump() {
	if quickAI.tick != nil {
		quickAI.tick.Update(func(v int) int { return v + 1 })
	}
}

func quickSingleLine(text string) string {
	var out strings.Builder
	space := false
	for _, c := range text {
		if c == '\r' || c == '\n' || c == '\t' {
			space = out.Len() > 0
			continue
		}
		if space {
			out.WriteByte(' ')
		}
		space = false
		out.WriteRune(c)
	}
	return out.String()
}

func (l *launcher) openQuickAI(question string) {
	quickAIReset()
	sc := &screen{
		title:       "Ask AI…",
		placeholder: "Ask a question and press Enter...",
		tick:        ui.NewSignal(0),
	}
	quickAI.tick = sc.tick
	sc.items = func(q string) []result { return l.quickAIItems(q) }
	sc.onClose = func() {
		quickAIReset()
		quickAI.tick = nil
	}
	l.push(sc)
	if question != "" {
		quickAIStart(l, question)
	}
	quickAITickBump()
}

func (l *launcher) quickAIItems(q string) []result {
	if quickAI.Streaming {
		title := "Thinking…"
		if quickAI.Answer != "" {
			title = quickSingleLine(quickAI.Answer)
		}
		return []result{{
			key: "quickai:stream", kind: kindItem, title: title, right: "Streaming",
			icon: sparklesIcon, action: "Stop", keepOpen: true,
			run: func() error {
				quickAICancel()
				quickAI.HasResult = true
				if quickAI.Answer == "" {
					quickAI.Error = "Stopped."
				}
				quickAITickBump()
				return nil
			},
		}}
	}
	if quickAI.HasResult && (q == "" || q == quickAI.Question) {
		answer := quickAI.Answer
		errorText := quickAI.Error
		title := answer
		if errorText != "" {
			title = errorText
		}
		if title == "" {
			title = "Quick AI"
		}
		right := "Enter to copy"
		if errorText != "" {
			right = "Error"
		}
		return []result{{
			key: "quickai:result", kind: kindItem, title: quickSingleLine(title), right: right,
			icon: sparklesIcon, action: "Copy Answer", keepOpen: false,
			run: func() error {
				if answer != "" {
					l.copyText(answer)
				}
				return nil
			},
		}}
	}
	if q != "" {
		question := q
		return []result{{
			key: "quickai:ask", kind: kindItem, title: "Ask AI", right: "Ask",
			icon: sparklesIcon, action: "Ask", keepOpen: true,
			run: func() error {
				quickAIStart(l, question)
				quickAITickBump()
				return nil
			},
		}}
	}
	return []result{{
		key: "quickai:hint", kind: kindItem, title: "Quick AI",
		right: "Type a question and press Enter", icon: sparklesIcon, keepOpen: true,
	}}
}

// ---- API key prompt ------------------------------------------------------

func promptAIAPIKey(l *launcher) {
	aiEnsureRuntime(l)
	cfg := aiCurrentConfig()
	_, keysPath, _, _ := aiRuntime()
	provider := "OpenAI-compatible"
	if cfg.Provider == aiAnthropic {
		provider = "Anthropic"
	}
	keySig := ui.NewSignal("")
	errSig := ui.NewSignal("")
	var win *mygo.Window
	save := func() {
		key := strings.TrimSpace(keySig.Peek())
		if key == "" {
			errSig.Set("Enter an API key.")
			return
		}
		if !aiSaveAPIKey(keysPath, key) {
			errSig.Set("Could not save the AI API key.")
			return
		}
		if win != nil {
			win.Destroy()
		}
	}
	closeWin := func() {
		if win != nil {
			win.Destroy()
		}
	}
	view := func() {
		c := ui.Current()
		ncApplyDarkTheme(c)
		ui.Shortcut(0, ui.KeyEscape, closeWin)
		ui.Column().Style(s.Of(s.Width(s.Fill), s.Height(s.Fill), s.Padding(20), s.Gap(10))).Children(func() {
			ui.Text("API key for " + provider + ". Stored encrypted with Windows DPAPI:").
				Style(s.Of(s.FontSize(12), s.TextColor(s.Palette.TextMuted), s.Wrap(true)))
			in := ui.TextInput(keySig).Password(true).Placeholder("Paste API key").OnSubmit(save).Label("API key")
			in.Style(s.Of(s.Width(s.Fill), s.Padding(8, 10)))
			in.Focus()
			ui.Show(func() bool { return errSig.Get() != "" }, func() {
				ui.Text(errSig).Style(s.Of(s.FontSize(12), s.TextColor(s.Hex("#ff6b6b"))))
			})
			ui.Row().Style(s.Of(s.Direction(s.Horizontal), s.Gap(8), s.Justify(s.End))).Children(func() {
				ui.Button("Cancel").OnClick(closeWin)
				ui.PrimaryButton("Save").OnClick(save)
			})
		})
	}
	win = mygo.NewWindow(mygo.WindowOptions{
		Title:           "Set AI API Key",
		Width:           460,
		Height:          190,
		DisableResize:   true,
		DisableMaximize: true,
		BackgroundColor: "#1f1f1f",
		Content:         ui.View(view),
	})
}
