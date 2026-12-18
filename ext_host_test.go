package main

import (
	"bufio"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/SergioJuniorCE/nanocast/internal/ext"
)

func init() {
	if os.Getenv("NANOCAST_EXT_HELPER") == "1" {
		return
	}
	if exe, err := os.Executable(); err == nil {
		extHelperPathOverride = exe
		extHelperEnv = []string{"NANOCAST_EXT_HELPER=1"}
	}
}

type testChild struct {
	t      *testing.T
	cmd    *exec.Cmd
	in     io.WriteCloser
	lines  chan string
	done   chan struct{}
	closed bool
}

func startChild(t *testing.T, fixture, command, support string) *testChild {
	t.Helper()
	helper := extHelperPathOverride
	if helper == "" {
		exe, err := os.Executable()
		if err != nil {
			t.Fatal(err)
		}
		helper = filepath.Join(filepath.Dir(exe), "nanocast-ext.exe")
	}
	cmd := exec.Command(helper, fixture, command, support)
	if len(extHelperEnv) > 0 {
		cmd.Env = append(os.Environ(), extHelperEnv...)
	}
	in, err := cmd.StdinPipe()
	if err != nil {
		t.Fatal(err)
	}
	out, err := cmd.StdoutPipe()
	if err != nil {
		t.Fatal(err)
	}
	cmd.Stderr = io.Discard
	if err := cmd.Start(); err != nil {
		t.Fatalf("start helper: %v", err)
	}
	c := &testChild{t: t, cmd: cmd, in: in, lines: make(chan string, 64), done: make(chan struct{})}
	go func() {
		defer close(c.done)
		reader := bufio.NewReader(out)
		for {
			line, err := reader.ReadString('\n')
			if len(line) > 0 {
				line = strings.TrimSuffix(line, "\n")
				line = strings.TrimSuffix(line, "\r")
				if line != "" {
					c.lines <- line
				}
			}
			if err != nil {
				return
			}
		}
	}()
	t.Cleanup(c.close)
	return c
}

func (c *testChild) send(line string) bool {
	if c.closed {
		return false
	}
	_, err := io.WriteString(c.in, line+"\n")
	return err == nil
}

func (c *testChild) readEvent(timeout time.Duration) ext.Event {
	c.t.Helper()
	deadline := time.After(timeout)
	for {
		select {
		case line, ok := <-c.lines:
			if !ok {
				c.t.Fatal("helper closed stdout before an event")
			}
			event, ok := ext.ParseEvent(line)
			if !ok {
				c.t.Fatalf("bad event line: %s", line)
			}
			if event.Type == ext.EventLog {
				continue
			}
			return event
		case <-deadline:
			c.t.Fatal("timed out waiting for helper event")
		}
	}
}

func (c *testChild) renderTree() any {
	c.t.Helper()
	event := c.readEvent(5 * time.Second)
	if event.Type != ext.EventRender {
		c.t.Fatalf("event type = %v, want render", event.Type)
	}
	return event.Tree
}

func (c *testChild) close() {
	if c.closed {
		return
	}
	c.closed = true
	_ = c.send(ext.RequestStop())
	_ = c.in.Close()
	select {
	case <-c.done:
	case <-time.After(time.Second):
	}
	wait := make(chan struct{})
	go func() {
		_ = c.cmd.Wait()
		close(wait)
	}()
	select {
	case <-wait:
	case <-time.After(time.Second):
		_ = c.cmd.Process.Kill()
		<-wait
	}
}

func startAPIFixture(t *testing.T, command, support string) *testChild {
	return startChild(t, filepath.Join("testdata", "raycast-api"), command, support)
}

type loopbackServer struct {
	mu   sync.Mutex
	seen strings.Builder
	srv  *http.Server
	ln   net.Listener
}

func startLoopback(t *testing.T) *loopbackServer {
	t.Helper()
	ln, err := net.Listen("tcp", "127.0.0.1:47321")
	if err != nil {
		t.Fatalf("listen loopback: %v", err)
	}
	s := &loopbackServer{ln: ln}
	mux := http.NewServeMux()
	mux.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		body, _ := io.ReadAll(r.Body)
		var seen strings.Builder
		fmt.Fprintf(&seen, "%s %s\n", r.Method, r.URL.RequestURI())
		for name, values := range r.Header {
			for _, value := range values {
				fmt.Fprintf(&seen, "%s: %s\n", strings.ToLower(name), value)
			}
		}
		seen.Write(body)
		s.mu.Lock()
		s.seen.WriteString(seen.String())
		s.mu.Unlock()
		switch r.URL.Path {
		case "/get":
			w.Header().Set("X-Reply", "pong")
			w.WriteHeader(http.StatusOK)
			_, _ = io.WriteString(w, "hello-get")
		case "/post":
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(http.StatusOK)
			_, _ = io.WriteString(w, `{"received":`+ext.Quote(string(body))+`}`)
		case "/missing":
			w.WriteHeader(http.StatusNotFound)
			_, _ = io.WriteString(w, "nope")
		case "/slow":
			time.Sleep(1500 * time.Millisecond)
			w.WriteHeader(http.StatusOK)
			_, _ = io.WriteString(w, "late")
		default:
			w.WriteHeader(http.StatusNotFound)
			_, _ = io.WriteString(w, "unknown")
		}
	})
	s.srv = &http.Server{Handler: mux}
	go func() { _ = s.srv.Serve(ln) }()
	t.Cleanup(func() {
		_ = s.srv.Close()
	})
	return s
}

func (s *loopbackServer) Seen() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.seen.String()
}

func TestExtensionsHostHello(t *testing.T) {
	support := t.TempDir()
	child := startChild(t, filepath.Join("testdata", "raycast-hello"), "hello", support)
	view := ext.MapTree(child.renderTree(), "")
	if !view.Valid || view.Searchable {
		t.Fatalf("view = %+v", view)
	}
	if len(view.Rows) != 3 {
		t.Fatalf("rows = %d: %+v", len(view.Rows), view.Rows)
	}
	if !view.Rows[0].Header || view.Rows[0].Title != "Greetings" {
		t.Errorf("row0 = %+v", view.Rows[0])
	}
	row := view.Rows[1]
	if row.Title != "Hello! 0" || row.Subtitle != "hello@fixture-ext" || row.IconText != "H" || row.Detail != "0" {
		t.Errorf("row1 = %+v", row)
	}
	if len(row.Actions) != 2 || row.Actions[0].Title != "Copy Greeting" || row.Actions[1].Title != "Increment" {
		t.Errorf("actions = %+v", row.Actions)
	}
	if row.Actions[0].Handler == "" || row.Actions[1].Handler == "" {
		t.Error("empty action handler")
	}
	if last := view.Rows[2]; last.Title != "Second item" || last.Subtitle != "Subtitle" || last.Detail != "two" {
		t.Errorf("row2 = %+v", last)
	}
	storageData, err := os.ReadFile(filepath.Join(support, "storage.json"))
	if err != nil {
		t.Fatalf("storage.json: %v", err)
	}
	if !strings.Contains(string(storageData), `"firstRun"`) || !strings.Contains(string(storageData), `"yes"`) {
		t.Errorf("storage = %s", storageData)
	}

	if !child.send(ext.RequestAction(row.Actions[1].Handler)) {
		t.Fatal("send increment failed")
	}
	incremented := ext.MapTree(child.renderTree(), "")
	if incremented.Rows[1].Title != "Hello! 1" || incremented.Rows[1].Detail != "1" {
		t.Errorf("incremented row = %+v", incremented.Rows[1])
	}
	if !child.send(ext.RequestAction(incremented.Rows[1].Actions[0].Handler)) {
		t.Fatal("send copy failed")
	}
	sawCopy, sawClose := false, false
	for i := 0; i < 2; i++ {
		event := child.readEvent(5 * time.Second)
		if event.Type == ext.EventClipboardCopy {
			if event.Text != "Hello!" {
				t.Errorf("copied text = %q", event.Text)
			}
			sawCopy = true
		} else if event.Type == ext.EventClose {
			sawClose = true
		}
	}
	if !sawCopy || !sawClose {
		t.Errorf("sawCopy=%v sawClose=%v", sawCopy, sawClose)
	}
}

func TestExtensionsHostSearch(t *testing.T) {
	support := t.TempDir()
	child := startChild(t, filepath.Join("testdata", "raycast-hello"), "search", support)
	view := ext.MapTree(child.renderTree(), "")
	if !view.Valid || !view.Searchable || view.SearchHandler == "" {
		t.Fatalf("view = %+v", view)
	}
	if len(view.Rows) != 3 || view.Rows[0].Title != "alpha" || view.Rows[1].Title != "beta" || view.Rows[2].Title != "gamma" {
		t.Fatalf("rows = %+v", view.Rows)
	}
	if !child.send(ext.RequestSearch("be")) {
		t.Fatal("send search failed")
	}
	filtered := ext.MapTree(child.renderTree(), "")
	if len(filtered.Rows) != 1 || filtered.Rows[0].Title != "beta" {
		t.Errorf("filtered rows = %+v", filtered.Rows)
	}
}

func TestExtensionsHostRun(t *testing.T) {
	support := t.TempDir()
	child := startChild(t, filepath.Join("testdata", "raycast-hello"), "run", support)
	sawToast, sawClipboard, sawDone := false, false, false
	for i := 0; i < 3; i++ {
		event := child.readEvent(5 * time.Second)
		switch event.Type {
		case ext.EventToast:
			if event.Title != "Fixture" || event.Message != "running" {
				t.Errorf("toast = %+v", event)
			}
			sawToast = true
		case ext.EventClipboardCopy:
			if event.Text != "fixture-run" {
				t.Errorf("clipboard = %q", event.Text)
			}
			sawClipboard = true
		case ext.EventDone:
			sawDone = true
		}
	}
	if !sawToast || !sawClipboard || !sawDone {
		t.Errorf("toast=%v clipboard=%v done=%v", sawToast, sawClipboard, sawDone)
	}
}

func TestExtensionsHostDetail(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "detail", support)
	view := ext.MapTree(child.renderTree(), "")
	if !view.Valid || view.Kind != ext.ViewDetail {
		t.Fatalf("view = %+v", view)
	}
	if len(view.DetailActions) != 1 || view.DetailActions[0].Title != "Copy" {
		t.Errorf("detail actions = %+v", view.DetailActions)
	}
	if len(view.Metadata) != 3 || !view.Metadata[2].Separator {
		t.Errorf("metadata = %+v", view.Metadata)
	}
	if len(view.Rows) != 7 {
		t.Fatalf("rows = %d: %+v", len(view.Rows), view.Rows)
	}
	if !view.Rows[0].Header || view.Rows[0].Title != "Details" {
		t.Errorf("rows[0] = %+v", view.Rows[0])
	}
	if view.Rows[1].Title != "Field" || view.Rows[1].Subtitle != "Value" {
		t.Errorf("rows[1] = %+v", view.Rows[1])
	}
	if view.Rows[2].Title != "Site" || view.Rows[2].LinkURL != "https://example.test/" {
		t.Errorf("rows[2] = %+v", view.Rows[2])
	}
	if view.Rows[3].MDStyle != ext.MarkdownHeading1 || view.Rows[3].Title != "Title" {
		t.Errorf("rows[3] = %+v", view.Rows[3])
	}
	if len(view.Rows[4].Runs) != 7 {
		t.Errorf("rows[4] runs = %d: %+v", len(view.Rows[4].Runs), view.Rows[4].Runs)
	}
	if view.Rows[4].LinkURL != "https://example.test/" {
		t.Errorf("rows[4] link = %q", view.Rows[4].LinkURL)
	}
	if view.Rows[5].MDStyle != ext.MarkdownBullet || view.Rows[5].Title != "\u2022 item one" {
		t.Errorf("rows[5] = %+v", view.Rows[5])
	}
	if view.Rows[6].MDStyle != ext.MarkdownCode || view.Rows[6].Title != "let x = 1;" {
		t.Errorf("rows[6] = %+v", view.Rows[6])
	}
	if len(view.Rows[3].Actions) != 1 || view.Rows[3].Actions[0].Title != "Copy" {
		t.Errorf("rows[3] actions = %+v", view.Rows[3].Actions)
	}
}

func TestExtensionsHostForm(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "form", support)
	view := ext.MapTree(child.renderTree(), "")
	if !view.Valid || view.Kind != ext.ViewForm {
		t.Fatalf("view = %+v", view)
	}
	if len(view.Fields) != 4 {
		t.Fatalf("fields = %+v", view.Fields)
	}
	if view.Fields[0].Type != "textfield" || view.Fields[0].Title != "Name" || view.Fields[0].Value != "start" || view.Fields[0].Handler == "" {
		t.Errorf("field0 = %+v", view.Fields[0])
	}
	if view.Fields[1].Type != "textarea" || view.Fields[1].Title != "Bio" || view.Fields[1].Handler == "" {
		t.Errorf("field1 = %+v", view.Fields[1])
	}
	if view.Fields[2].Type != "checkbox" || view.Fields[2].Value != "false" {
		t.Errorf("field2 = %+v", view.Fields[2])
	}
	if view.Fields[3].Type != "dropdown" || view.Fields[3].Value != "red" {
		t.Errorf("field3 = %+v", view.Fields[3])
	}
	if len(view.Fields[3].Options) != 2 || view.Fields[3].Options[1].Value != "blue" || view.Fields[3].Options[1].Title != "Blue" {
		t.Errorf("options = %+v", view.Fields[3].Options)
	}
	if len(view.FormActions) != 1 || view.FormActions[0].Title != "Save" {
		t.Errorf("form actions = %+v", view.FormActions)
	}
	if len(view.Rows) != 5 {
		t.Fatalf("rows = %d", len(view.Rows))
	}
	if view.Rows[0].FormField != 0 || view.Rows[3].FormField != 3 || view.Rows[4].Title != "Save" {
		t.Errorf("rows = %+v", view.Rows)
	}

	step := func(handler, args string) ext.RenderView {
		if !child.send(ext.RequestActionArgs(handler, args)) {
			t.Fatal("send action failed")
		}
		return ext.MapTree(child.renderTree(), "")
	}
	view = step(view.Fields[0].Handler, `["Alice"]`)
	if view.Fields[0].Value != "Alice" || view.Rows[0].Subtitle != "Alice" {
		t.Errorf("after name: %+v", view.Fields[0])
	}
	view = step(view.Fields[1].Handler, `["line one\nline two"]`)
	if view.Fields[1].Value != "line one\nline two" || view.Rows[1].Subtitle != "line one\nline two" {
		t.Errorf("after bio: %+v", view.Fields[1])
	}
	view = step(view.Fields[2].Handler, `[true]`)
	if view.Fields[2].Value != "true" || view.Rows[2].Subtitle != "[x]" {
		t.Errorf("after agree: %+v", view.Fields[2])
	}
	view = step(view.Fields[3].Handler, `["blue"]`)
	if view.Fields[3].Value != "blue" || view.Rows[3].Subtitle != "Blue" {
		t.Errorf("after color: %+v", view.Fields[3])
	}
	if !child.send(ext.RequestAction(view.FormActions[0].Handler)) {
		t.Fatal("send submit failed")
	}
	event := child.readEvent(5 * time.Second)
	if event.Type != ext.EventToast || event.Title != "Saved" {
		t.Fatalf("submit event = %+v", event)
	}
	want := `{"name":"Alice","bio":"line one\nline two","agree":true,"color":"blue"}`
	if event.Message != want {
		t.Errorf("submit message = %q, want %q", event.Message, want)
	}
}

func TestExtensionsHostNavigation(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "nav", support)
	view := ext.MapTree(child.renderTree(), "")
	if !view.Valid || view.Kind != ext.ViewList || view.CanGoBack {
		t.Fatalf("view = %+v", view)
	}
	if len(view.Rows) != 1 || view.Rows[0].Title != "Home" || len(view.Rows[0].Actions) != 1 ||
		view.Rows[0].Actions[0].Handler == "" {
		t.Fatalf("rows = %+v", view.Rows)
	}
	if !child.send(ext.RequestAction(view.Rows[0].Actions[0].Handler)) {
		t.Fatal("send go failed")
	}
	view = ext.MapTree(child.renderTree(), "")
	if !view.CanGoBack || len(view.Rows) != 2 || view.Rows[0].Title != "Second pushed" || view.Rows[1].Title != "Pop via hook" {
		t.Errorf("pushed view = %+v", view)
	}
	if !child.send(ext.RequestBack()) {
		t.Fatal("send back failed")
	}
	view = ext.MapTree(child.renderTree(), "")
	if view.CanGoBack || len(view.Rows) != 1 || view.Rows[0].Title != "Home" {
		t.Errorf("after back = %+v", view)
	}
	if !child.send(ext.RequestAction(view.Rows[0].Actions[0].Handler)) {
		t.Fatal("send go failed")
	}
	view = ext.MapTree(child.renderTree(), "")
	if !view.CanGoBack || len(view.Rows) != 2 || len(view.Rows[1].Actions) != 1 {
		t.Errorf("pushed again = %+v", view)
	}
	if !child.send(ext.RequestAction(view.Rows[1].Actions[0].Handler)) {
		t.Fatal("send pop failed")
	}
	view = ext.MapTree(child.renderTree(), "")
	if view.CanGoBack || len(view.Rows) != 1 || view.Rows[0].Title != "Home" {
		t.Errorf("after hook pop = %+v", view)
	}
}

func TestExtensionsHostGrid(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "grid", support)
	dir := filepath.Join("testdata", "raycast-api")
	view := ext.MapTree(child.renderTree(), dir)
	if !view.Valid || view.Kind != ext.ViewGrid || view.Columns != 2 {
		t.Fatalf("view = %+v", view)
	}
	if view.AspectRatio <= 1.77 || view.AspectRatio >= 1.78 {
		t.Errorf("aspect = %v", view.AspectRatio)
	}
	if view.Fit != ext.GridFill || view.Inset != ext.GridInsetMedium {
		t.Errorf("fit/inset = %v/%v", view.Fit, view.Inset)
	}
	if len(view.Rows) != 3 {
		t.Fatalf("rows = %+v", view.Rows)
	}
	if !view.Rows[0].Header || view.Rows[0].Title != "Tiles" {
		t.Errorf("row0 = %+v", view.Rows[0])
	}
	if view.Rows[1].Title != "First tile" || view.Rows[1].Subtitle != "One" || view.Rows[1].IconText != "G" {
		t.Errorf("row1 = %+v", view.Rows[1])
	}
	if len(view.Rows[1].Actions) != 1 || view.Rows[1].Actions[0].Title != "Copy" {
		t.Errorf("row1 actions = %+v", view.Rows[1].Actions)
	}
	wantIcon := filepath.Join(dir, "assets", "icon.png")
	if view.Rows[2].Title != "Second tile" || view.Rows[2].IconPath != wantIcon {
		t.Errorf("row2 = %+v, want icon %q", view.Rows[2], wantIcon)
	}
}

func TestExtensionsHostIcons(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "icon", support)
	dir := filepath.Join("testdata", "raycast-api")
	view := ext.MapTree(child.renderTree(), dir)
	if len(view.Rows) != 2 {
		t.Fatalf("rows = %+v", view.Rows)
	}
	wantIcon := filepath.Join(dir, "assets", "icon.png")
	if view.Rows[0].IconPath != wantIcon || view.Rows[0].IconText != "" {
		t.Errorf("row0 = %+v", view.Rows[0])
	}
	if view.Rows[1].IconPath != "" || view.Rows[1].IconText != "G" {
		t.Errorf("row1 = %+v", view.Rows[1])
	}
}

func TestExtensionsHostCompat(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "compat", support)
	dir := filepath.Join("testdata", "raycast-api")
	view := ext.MapTree(child.renderTree(), dir)
	if !view.Valid || len(view.Rows) != 13 {
		t.Fatalf("rows = %d: %+v", len(view.Rows), view.Rows)
	}
	want := []string{
		"url:https:|example.test:8080|/b|?x=1|#h",
		"urlparams:a=b+c&n=1&n=2|1|1,2|true",
		"buffer:aGk=|hi|YQBiAA==|abc|true",
		"cryptorand:true|true|true|5",
		"sha1:a9993e364706816aba3e25717850c26c9cd0d89d|a9993e364706816aba3e25717850c26c9cd0d89d",
		"text:héllo 😀|11",
		"clone:2|3|true|1970-01-01T00:00:00.000Z",
		`path:C:\ext\assets\test.txt|c|.txt`,
		"fs:compat-asset",
		"outside:ENOENT",
		"events:function|ab",
		"promisify:function",
		"os:Windows_NT|win32",
	}
	for i, w := range want {
		if view.Rows[i].Title != w {
			t.Errorf("row %d = %q, want %q", i, view.Rows[i].Title, w)
		}
	}
}

func TestExtensionsHostReact(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "react", support)
	var view ext.RenderView
	settled := false
	for i := 0; i < 6 && !settled; i++ {
		view = ext.MapTree(child.renderTree(), "")
		if len(view.Rows) == 12 && view.Rows[3].Title == "sync:s1:cached" {
			settled = true
		}
	}
	if !settled {
		t.Fatalf("react did not settle: %+v", view.Rows)
	}
	want := []string{
		"id::r1:", "hook:1", "reducer:2", "sync:s1:cached", "memocb:42:cb", "ctx:default",
		"ctx:provided", "fwd:x:r1", "memo:7", "class:1:c", "boundary:boom", "children:2:true:b",
	}
	for i, w := range want {
		if view.Rows[i].Title != w {
			t.Errorf("row %d = %q, want %q", i, view.Rows[i].Title, w)
		}
	}
}

func TestExtensionsHostDropdown(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "dropdown", support)
	var view ext.RenderView
	ready := false
	for i := 0; i < 6 && !ready; i++ {
		view = ext.MapTree(child.renderTree(), "")
		if view.Searchable && len(view.Rows) >= 3 {
			ready = true
		}
	}
	if !ready {
		t.Fatalf("dropdown did not settle: %+v", view)
	}
	if !view.Valid || view.Kind != ext.ViewList {
		t.Fatalf("view = %+v", view)
	}
	if !view.Rows[0].Header || view.Rows[0].Title != "Results" {
		t.Errorf("row0 = %+v", view.Rows[0])
	}
	if view.Rows[1].Title != "topic:front:search:" || len(view.Rows[1].Actions) != 1 ||
		view.Rows[1].Actions[0].Title != "Open Details" {
		t.Errorf("row1 = %+v", view.Rows[1])
	}
	if view.Rows[2].Title != "second" || view.CanGoBack {
		t.Errorf("row2 = %+v", view.Rows[2])
	}
	if !child.send(ext.RequestAction(view.Rows[1].Actions[0].Handler)) {
		t.Fatal("send open details failed")
	}
	detail := false
	for i := 0; i < 4 && !detail; i++ {
		view = ext.MapTree(child.renderTree(), "")
		if view.Kind == ext.ViewDetail {
			detail = true
		}
	}
	if !detail || !view.CanGoBack {
		t.Fatalf("detail view = %+v", view)
	}
	if len(view.Rows) != 1 || view.Rows[0].Title != "front" {
		t.Errorf("detail rows = %+v", view.Rows)
	}
	if len(view.DetailActions) != 1 || view.DetailActions[0].Title != "Pop Detail" {
		t.Errorf("detail actions = %+v", view.DetailActions)
	}
	if !child.send(ext.RequestBack()) {
		t.Fatal("send back failed")
	}
	back := false
	for i := 0; i < 4 && !back; i++ {
		view = ext.MapTree(child.renderTree(), "")
		if view.Kind == ext.ViewList && !view.CanGoBack && len(view.Rows) >= 3 {
			back = true
		}
	}
	if !back || view.Rows[1].Title != "topic:front:search:" {
		t.Fatalf("after back = %+v", view)
	}
	if !child.send(ext.RequestSearch("hidden")) {
		t.Fatal("send search hidden failed")
	}
	empty := false
	for i := 0; i < 4 && !empty; i++ {
		view = ext.MapTree(child.renderTree(), "")
		if len(view.Rows) == 1 && view.Rows[0].Title == "Nothing here" {
			empty = true
		}
	}
	if !empty {
		t.Fatalf("empty view = %+v", view.Rows)
	}
	if view.Rows[0].Subtitle != "Try again" || len(view.Rows[0].Actions) != 1 ||
		view.Rows[0].Actions[0].Title != "Reset" || view.Rows[0].Actions[0].Handler == "" {
		t.Errorf("empty row = %+v", view.Rows[0])
	}
	if !child.send(ext.RequestAction(view.Rows[0].Actions[0].Handler)) {
		t.Fatal("send reset failed")
	}
	reset := false
	for i := 0; i < 4 && !reset; i++ {
		view = ext.MapTree(child.renderTree(), "")
		if len(view.Rows) >= 3 && view.Rows[1].Title == "topic:front:search:" {
			reset = true
		}
	}
	if !reset {
		t.Fatalf("reset view = %+v", view.Rows)
	}
}

func TestExtensionsHostGridSearch(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "gridsearch", support)
	view := ext.MapTree(child.renderTree(), "")
	if !view.Valid || view.Kind != ext.ViewGrid || !view.Searchable || view.SearchHandler == "" || view.Columns != 2 {
		t.Fatalf("view = %+v", view)
	}
	if len(view.Rows) != 3 || view.Rows[0].Title != "alpha" || view.Rows[1].Title != "beta" {
		t.Fatalf("rows = %+v", view.Rows)
	}
	if !child.send(ext.RequestSearch("be")) {
		t.Fatal("send search failed")
	}
	view = ext.MapTree(child.renderTree(), "")
	if len(view.Rows) != 1 || view.Rows[0].Title != "beta" {
		t.Errorf("filtered rows = %+v", view.Rows)
	}
}

func TestExtensionsHostUncontrolled(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "uncontrolled", support)
	view := ext.MapTree(child.renderTree(), "")
	if !view.Valid || view.Kind != ext.ViewForm || len(view.Fields) != 5 {
		t.Fatalf("view = %+v", view)
	}
	if view.Fields[0].Value != "start" || view.Fields[2].Value != "" || view.Fields[3].Value != "true" || view.Fields[4].Value != "red" {
		t.Errorf("initial fields = %+v", view.Fields)
	}
	for _, field := range view.Fields {
		if field.Handler == "" {
			t.Errorf("field %+v has no handler", field)
		}
	}
	edit := func(index int, args, expected string) {
		if !child.send(ext.RequestActionArgs(view.Fields[index].Handler, args)) {
			t.Fatal("send edit failed")
		}
		view = ext.MapTree(child.renderTree(), "")
		if view.Fields[index].Value != expected {
			t.Errorf("field %d = %q, want %q", index, view.Fields[index].Value, expected)
		}
	}
	edit(0, `["Alice"]`, "Alice")
	edit(1, `["hello"]`, "hello")
	if view.Fields[0].Value != "Alice" {
		t.Errorf("field 0 lost = %q", view.Fields[0].Value)
	}
	edit(2, `["line1\nline2"]`, "line1\nline2")
	if view.Fields[0].Value != "Alice" || view.Fields[1].Value != "hello" {
		t.Errorf("fields lost = %+v", view.Fields)
	}
	edit(3, `[false]`, "false")
	edit(4, `["blue"]`, "blue")
	if len(view.FormActions) != 1 || view.FormActions[0].Handler == "" {
		t.Fatalf("form actions = %+v", view.FormActions)
	}
	if !child.send(ext.RequestAction(view.FormActions[0].Handler)) {
		t.Fatal("send submit failed")
	}
	event := child.readEvent(5 * time.Second)
	if event.Type != ext.EventToast || event.Title != "Submitted" {
		t.Fatalf("submit event = %+v", event)
	}
	want := `{"name":"Alice","note":"hello","bio":"line1\nline2","agree":false,"color":"blue"}`
	if event.Message != want {
		t.Errorf("submit message = %q, want %q", event.Message, want)
	}
}

func TestExtensionsHostFetch(t *testing.T) {
	server := startLoopback(t)
	support := t.TempDir()
	child := startAPIFixture(t, "fetch", support)
	var lines []string
	for i := 0; i < 5 && len(lines) == 0; i++ {
		event := child.readEvent(8 * time.Second)
		if event.Type != ext.EventRender {
			t.Fatalf("event = %+v", event)
		}
		view := ext.MapTree(event.Tree, "")
		if len(view.Rows) >= 4 {
			for _, row := range view.Rows {
				lines = append(lines, row.Title)
			}
		}
	}
	if len(lines) != 4 {
		t.Fatalf("lines = %v", lines)
	}
	want := []string{
		"get:200:pong:hello-get",
		`post:200:{"received":"{\"a\":1}"}`,
		"missing:404:false:nope",
		"timeout:true",
	}
	for i, w := range want {
		if lines[i] != w {
			t.Errorf("line %d = %q, want %q", i, lines[i], w)
		}
	}
	child.close()
	seen := strings.ToLower(server.Seen())
	if !strings.Contains(seen, "x-test: yes") {
		t.Errorf("server did not see X-Test header: %s", seen)
	}
	if !strings.Contains(seen, `{"a":1}`) {
		t.Errorf("server did not see POST body: %s", seen)
	}
}

func TestExtensionsHostTimers(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "timers", support)
	var lines []string
	sawCancelled := false
	for i := 0; i < 20; i++ {
		view := ext.MapTree(child.renderTree(), "")
		lines = lines[:0]
		for _, row := range view.Rows {
			lines = append(lines, row.Title)
			if strings.Contains(row.Title, "cancelled") {
				sawCancelled = true
			}
		}
		timeout := len(lines) > 1 && lines[1] == "log: timeout"
		ticks := len(lines) > 0 && strings.HasPrefix(lines[0], "ticks:") && lines[0] != "ticks:0" && lines[0] != "ticks:1"
		if timeout && ticks {
			break
		}
	}
	if len(lines) != 2 {
		t.Fatalf("lines = %v", lines)
	}
	if lines[0] == "ticks:0" || lines[0] == "ticks:1" {
		t.Errorf("ticks did not advance: %q", lines[0])
	}
	if lines[1] != "log: timeout" || sawCancelled {
		t.Errorf("lines = %v sawCancelled=%v", lines, sawCancelled)
	}
}

func TestExtensionsHostPrefs(t *testing.T) {
	support := t.TempDir()
	prefs := `{"saved":"persisted","enabled":true,"mode":"b"}`
	if err := os.WriteFile(filepath.Join(support, "preferences.json"), []byte(prefs), 0o644); err != nil {
		t.Fatal(err)
	}
	run := func(expectCounter string) {
		child := startAPIFixture(t, "prefs", support)
		var lines []string
		for i := 0; i < 5; i++ {
			view := ext.MapTree(child.renderTree(), "")
			lines = lines[:0]
			for _, row := range view.Rows {
				lines = append(lines, row.Title)
			}
			if len(lines) > 0 && lines[len(lines)-1] == "counter:"+expectCounter {
				break
			}
		}
		child.close()
		if len(lines) != 4 {
			t.Fatalf("lines = %v", lines)
		}
		want := []string{"saved:persisted", "enabled:true", "mode:b", "counter:" + expectCounter}
		for i := range want {
			if lines[i] != want[i] {
				t.Errorf("line %d = %q, want %q", i, lines[i], want[i])
			}
		}
	}
	run("1")
	run("2")
}

func TestExtensionsHostHTTP(t *testing.T) {
	server := startLoopback(t)
	support := t.TempDir()
	child := startAPIFixture(t, "http", support)
	var view ext.RenderView
	done := false
	for i := 0; i < 5 && !done; i++ {
		event := child.readEvent(8 * time.Second)
		if event.Type != ext.EventRender {
			t.Fatalf("event = %+v", event)
		}
		view = ext.MapTree(event.Tree, "")
		if len(view.Rows) == 1 && strings.HasPrefix(view.Rows[0].Title, "http:") {
			done = true
		}
	}
	if !done || view.Rows[0].Title != "http:200:pong:hello-get" {
		t.Fatalf("http view = %+v", view.Rows)
	}
	child.close()
	seen := strings.ToLower(server.Seen())
	if !strings.Contains(seen, "x-from: bridge") {
		t.Errorf("server did not see X-From header: %s", seen)
	}
}

func TestExtensionsHostFail(t *testing.T) {
	support := t.TempDir()
	child := startAPIFixture(t, "fail", support)
	event := child.readEvent(5 * time.Second)
	if event.Type != ext.EventError || !strings.Contains(event.Message, "sync-fail") {
		t.Fatalf("fail event = %+v", event)
	}
}
