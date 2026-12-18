// Line-delimited JSON protocol and helper-process pipe, ported from src/extensions.h.
package ext

import (
	"bufio"
	"errors"
	"io"
	"os"
	"os/exec"
	"strings"
	"sync"
	"time"
)

func RequestSearch(text string) string {
	return `{"type":"search","text":` + Quote(text) + `}`
}

func RequestActionArgs(handler, argsJSON string) string {
	if argsJSON == "" {
		argsJSON = "[]"
	}
	return `{"type":"action","handler":` + Quote(handler) + `,"args":` + argsJSON + `}`
}

func RequestAction(handler string) string {
	return RequestActionArgs(handler, "[]")
}

func RequestBack() string { return `{"type":"back"}` }
func RequestStop() string { return `{"type":"stop"}` }

type EventType int

const (
	EventUnknown EventType = iota
	EventRender
	EventToast
	EventClipboardCopy
	EventClipboardPaste
	EventOpen
	EventClose
	EventError
	EventDone
	EventLog
)

type Event struct {
	Type    EventType
	Tree    any
	Title   string
	Message string
	URL     string
	Style   string
	Text    string
	Level   string
}

// ParseEvent parses one protocol line.
func ParseEvent(line string) (Event, bool) {
	var out Event
	root, ok := ParseJSON([]byte(line))
	if !ok {
		return out, false
	}
	m, ok := root.(map[string]any)
	if !ok {
		return out, false
	}
	t := StringField(m, "type")
	switch t {
	case "render":
		out.Type = EventRender
		tree, ok := m["tree"].(map[string]any)
		if !ok {
			return Event{}, false
		}
		out.Tree = tree
	case "toast":
		out.Type = EventToast
		out.Style = StringField(m, "style")
		out.Title = StringField(m, "title")
		out.Message = StringField(m, "message")
	case "clipboard":
		if StringField(m, "action") == "paste" {
			out.Type = EventClipboardPaste
		} else {
			out.Type = EventClipboardCopy
		}
		out.Text = StringField(m, "text")
	case "open":
		out.Type = EventOpen
		out.URL = StringField(m, "url")
	case "close":
		out.Type = EventClose
	case "error":
		out.Type = EventError
		out.Message = StringField(m, "message")
	case "done":
		out.Type = EventDone
	case "log":
		out.Type = EventLog
		out.Level = StringField(m, "level")
		out.Message = StringField(m, "message")
	}
	return out, true
}

// Host is one helper child process talking line-delimited JSON.
type Host struct {
	mu         sync.Mutex
	cmd        *exec.Cmd
	stdin      io.WriteCloser
	stdout     io.ReadCloser
	waitCh     chan error
	readerDone chan struct{}
	stopped    bool
}

// StartHostOptions configures a helper child.
type StartHostOptions struct {
	HelperExe    string
	ExtraEnv     []string
	ExtensionDir string
	CommandName  string
	SupportDir   string
	OnLine       func(string)
}

// Start launches the helper and starts reading its output. OnLine is called
// from the reader goroutine for each non-empty line.
func (h *Host) Start(opts StartHostOptions) error {
	h.Stop()
	if opts.HelperExe == "" || opts.ExtensionDir == "" || opts.CommandName == "" {
		return errors.New("missing extension host arguments")
	}
	cmd := exec.Command(opts.HelperExe, opts.ExtensionDir, opts.CommandName, opts.SupportDir)
	hideProcessWindow(cmd)
	if len(opts.ExtraEnv) > 0 {
		cmd.Env = append(os.Environ(), opts.ExtraEnv...)
	}
	stdin, err := cmd.StdinPipe()
	if err != nil {
		return err
	}
	stdout, err := cmd.StdoutPipe()
	if err != nil {
		_ = stdin.Close()
		return err
	}
	devNull, err := os.OpenFile(os.DevNull, os.O_WRONLY, 0)
	if err == nil {
		cmd.Stderr = devNull
	}
	if err := cmd.Start(); err != nil {
		if devNull != nil {
			_ = devNull.Close()
		}
		_ = stdin.Close()
		_ = stdout.Close()
		return err
	}
	if devNull != nil {
		_ = devNull.Close()
	}
	waitCh := make(chan error, 1)
	go func() { waitCh <- cmd.Wait() }()
	readerDone := make(chan struct{})
	go func() {
		defer close(readerDone)
		reader := bufio.NewReader(stdout)
		for {
			line, err := reader.ReadString('\n')
			if len(line) > 0 && strings.HasSuffix(line, "\n") {
				line = strings.TrimSuffix(line, "\n")
				line = strings.TrimSuffix(line, "\r")
				if line != "" && opts.OnLine != nil {
					opts.OnLine(line)
				}
			}
			if err != nil {
				return
			}
		}
	}()
	h.mu.Lock()
	h.cmd = cmd
	h.stdin = stdin
	h.stdout = stdout
	h.waitCh = waitCh
	h.readerDone = readerDone
	h.stopped = false
	h.mu.Unlock()
	return nil
}

// Send writes one protocol line to the helper.
func (h *Host) Send(line string) bool {
	if line == "" || len(line) > 1<<20 {
		return false
	}
	h.mu.Lock()
	defer h.mu.Unlock()
	if h.stdin == nil {
		return false
	}
	data := line + "\n"
	_, err := h.stdin.Write([]byte(data))
	return err == nil
}

// Stop asks the helper to stop, then kills it if it does not exit promptly.
func (h *Host) Stop() {
	h.mu.Lock()
	in := h.stdin
	cmd := h.cmd
	out := h.stdout
	waitCh := h.waitCh
	readerDone := h.readerDone
	if in == nil && cmd == nil && out == nil {
		h.mu.Unlock()
		return
	}
	h.stdin = nil
	h.cmd = nil
	h.stdout = nil
	h.waitCh = nil
	h.readerDone = nil
	h.stopped = true
	h.mu.Unlock()

	if in != nil {
		_, _ = in.Write([]byte(RequestStop() + "\n"))
		_ = in.Close()
	}
	if cmd != nil && waitCh != nil {
		select {
		case <-waitCh:
		case <-time.After(time.Second):
			if cmd.Process != nil {
				_ = cmd.Process.Kill()
			}
			select {
			case <-waitCh:
			case <-time.After(time.Second):
			}
		}
	}
	if out != nil {
		_ = out.Close()
	}
	if readerDone != nil {
		select {
		case <-readerDone:
		case <-time.After(time.Second):
		}
	}
}

// Running reports whether a helper process is currently attached.
func (h *Host) Running() bool {
	h.mu.Lock()
	defer h.mu.Unlock()
	return h.cmd != nil
}

// Session is the palette's view of one extension command run.
type Session struct {
	Host         Host
	Started      bool
	Loading      bool
	Failed       bool
	Error        string
	View         RenderView
	Display      []int
	LastSearch   string
	SentSearch   bool
	ExtensionDir string
	SupportDir   string
}

func (s *Session) Close() {
	s.Host.Stop()
	s.Started = false
	s.Loading = false
	s.Failed = false
	s.Error = ""
	s.View = RenderView{}
	s.Display = nil
	s.LastSearch = ""
	s.SentSearch = false
	s.ExtensionDir = ""
	s.SupportDir = ""
}

// SessionStartOptions configures Session.Start.
type SessionStartOptions struct {
	HelperExe    string
	ExtraEnv     []string
	ExtensionDir string
	CommandName  string
	SupportDir   string
	OnEvent      func(Event)
	OnRawLine    func()
}

// Start closes any previous session and launches the helper for one command.
func (s *Session) Start(opts SessionStartOptions) bool {
	s.Close()
	err := s.Host.Start(StartHostOptions{
		HelperExe:    opts.HelperExe,
		ExtraEnv:     opts.ExtraEnv,
		ExtensionDir: opts.ExtensionDir,
		CommandName:  opts.CommandName,
		SupportDir:   opts.SupportDir,
		OnLine: func(line string) {
			if opts.OnRawLine != nil {
				opts.OnRawLine()
			}
			event, ok := ParseEvent(line)
			if !ok {
				return
			}
			if opts.OnEvent != nil {
				opts.OnEvent(event)
			}
		},
	})
	if err != nil {
		s.Failed = true
		s.Error = "Could not start the extension host."
		return false
	}
	s.ExtensionDir = opts.ExtensionDir
	s.SupportDir = opts.SupportDir
	s.Started = true
	s.Loading = true
	return true
}

func (s *Session) OnRender(tree any) {
	s.View = MapTree(tree, s.ExtensionDir)
	s.Loading = false
	s.Failed = false
	s.Error = ""
}

func (s *Session) OnError(message string) {
	s.Failed = true
	s.Loading = false
	if message == "" {
		s.Error = "The extension failed."
	} else {
		s.Error = message
	}
}

func (s *Session) Status() string {
	if s.Failed {
		return s.Error
	}
	if s.Loading {
		return "Loading..."
	}
	return ""
}

func (s *Session) Update(trimmed string) {
	if !s.Started {
		return
	}
	if s.View.Kind == ViewForm || s.View.Kind == ViewDetail {
		s.Display = make([]int, len(s.View.Rows))
		for i := range s.View.Rows {
			s.Display[i] = i
		}
		return
	}
	if s.View.Searchable {
		if !s.SentSearch || s.LastSearch != trimmed {
			s.SentSearch = true
			s.LastSearch = trimmed
			s.Host.Send(RequestSearch(trimmed))
		}
	}
	s.Display = FilteredRows(s.View, trimmed)
}
