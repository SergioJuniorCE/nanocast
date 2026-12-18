package main

import (
	"log"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"

	"github.com/SergioJuniorCE/nanocast/internal/ext"
	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

// extHelperPathOverride and extHelperEnv let tests point the feature at the
// test binary (re-executed in helper mode) instead of nanocast-ext.exe.
var (
	extHelperPathOverride string
	extHelperEnv          []string
)

//go:generate go build -trimpath -ldflags=-s -o ../../resources/nanocast-ext.exe github.com/SergioJuniorCE/nanocast/cmd/nanocast-ext

func init() {
	registerFeature(feature{name: "extensions", commands: extCommands})
}

func extHelperCommand() (string, []string) {
	if extHelperPathOverride != "" {
		return extHelperPathOverride, extHelperEnv
	}
	// mygo build ships resources/ (where go generate builds the helper);
	// a hand-built helper may also sit beside the exe.
	if dir, err := mygo.App.Path(mygo.PathResources); err == nil {
		if p := filepath.Join(dir, "nanocast-ext.exe"); fileExists(p) {
			return p, nil
		}
	}
	exe, err := os.Executable()
	if err != nil {
		return "", nil
	}
	return filepath.Join(filepath.Dir(exe), "nanocast-ext.exe"), nil
}

func fileExists(p string) bool { _, err := os.Stat(p); return err == nil }

var extRuns sync.Map // *launcher -> *extRun (the one active extension command)

type extRun struct {
	l          *launcher
	cmd        ext.Command
	session    ext.Session
	supportDir string
	isView     bool
	screen     *screen
	ui         *extUI
	uiCtx      atomic.Pointer[ui.Context]
	closed     atomic.Bool
	pendingMu  sync.Mutex
	pending    []func()
}

func currentExtRun(l *launcher) *extRun {
	if v, ok := extRuns.Load(l); ok {
		return v.(*extRun)
	}
	return nil
}

func closeExtensionRuns(l *launcher) {
	if run := currentExtRun(l); run != nil {
		run.close()
	}
}

func extensionsEnabledSetting() bool {
	v := strings.ToLower(strings.TrimSpace(settingString("Extensions", "enabled", "")))
	return v == "1" || v == "on" || v == "true"
}

func extCommands(l *launcher) []command {
	if !extensionsEnabledSetting() {
		return nil
	}
	root := filepath.Join(l.configDir, "extensions")
	_ = ensureDir(root)
	var out []command
	for _, c := range ext.ScanExtensions(root) {
		cmd := c
		kw := append([]string{cmd.ExtensionTitle, cmd.Description}, cmd.Keywords...)
		out = append(out, command{
			id:       cmd.ID,
			title:    cmd.Name,
			keywords: strings.Join(kw, " "),
			run:      func() error { return l.startExtensionCommand(cmd) },
			keepOpen: cmd.Mode != "no-view",
		})
	}
	return out
}

func (l *launcher) startExtensionCommand(cmd ext.Command) error {
	if old := currentExtRun(l); old != nil {
		old.close()
	}
	helper, env := extHelperCommand()
	support := ext.SupportDirFor(filepath.Join(l.configDir, "extension-data"), cmd.ExtensionName)
	run := &extRun{l: l, cmd: cmd, supportDir: support, isView: cmd.Mode != "no-view"}
	if run.isView {
		run.ui = newExtUI(run)
	}
	extRuns.Store(l, run)
	run.session.Start(ext.SessionStartOptions{
		HelperExe:    helper,
		ExtraEnv:     env,
		ExtensionDir: cmd.ExtensionDir,
		CommandName:  cmd.CommandName,
		SupportDir:   support,
		OnEvent: func(ev ext.Event) {
			run.post(func() { run.handleEvent(ev) })
		},
	})
	if run.isView {
		sc := &screen{
			title:       cmd.Name,
			placeholder: "Search…",
			tick:        run.ui.tick,
			body:        run.body,
			textKey:     run.textKey,
			items:       run.screenItems,
			onClose:     func() { run.close() },
		}
		run.screen = sc
		l.push(sc)
	} else if !run.session.Started {
		notifyExtension("Extension error", run.session.Error)
		run.close()
	}
	return nil
}

func notifyExtension(title, message string) {
	if title == "" && message == "" {
		return
	}
	if title == "" {
		title = "Extension"
	}
	_ = mygo.NewNotification(mygo.NotificationOptions{Title: title, Body: message}).Show()
}

func (run *extRun) post(fn func()) {
	if run.closed.Load() {
		return
	}
	if ctx := run.uiCtx.Load(); ctx != nil {
		ctx.Post(func() {
			if !run.closed.Load() {
				fn()
			}
		})
		return
	}
	if run.l.panel != nil {
		run.l.panel.Update(func() {
			if !run.closed.Load() {
				fn()
			}
		})
		return
	}
	run.pendingMu.Lock()
	run.pending = append(run.pending, fn)
	run.pendingMu.Unlock()
}

func (run *extRun) drainPending() {
	run.pendingMu.Lock()
	pending := run.pending
	run.pending = nil
	run.pendingMu.Unlock()
	for _, fn := range pending {
		if !run.closed.Load() {
			fn()
		}
	}
}

func (run *extRun) close() {
	if run.closed.Swap(true) {
		return
	}
	run.session.Close()
	if cur, ok := extRuns.Load(run.l); ok && cur.(*extRun) == run {
		extRuns.Delete(run.l)
	}
	if run.ui != nil {
		run.ui.closeIcons()
	}
}

func (run *extRun) refresh() {
	if run.ui == nil || run.closed.Load() {
		return
	}
	q := strings.TrimSpace(run.l.query.Peek())
	run.session.Update(q)
	run.ui.apply(run)
}

func (run *extRun) onQuery(q string) {
	if run.ui == nil || run.closed.Load() {
		return
	}
	run.session.Update(q)
	run.ui.apply(run)
}

func (run *extRun) handleEvent(ev ext.Event) {
	if run.closed.Load() {
		return
	}
	switch ev.Type {
	case ext.EventRender:
		run.session.OnRender(ev.Tree)
		run.refresh()
	case ext.EventError:
		run.session.OnError(ev.Message)
		if run.ui != nil {
			run.ui.apply(run)
		} else {
			notifyExtension("Extension error", ev.Message)
		}
	case ext.EventToast:
		if ev.Title != "" || ev.Message != "" {
			notifyExtension(ev.Title, ev.Message)
		}
	case ext.EventClipboardCopy:
		if run.l.copyText != nil {
			run.l.copyText(ev.Text)
		}
	case ext.EventClipboardPaste:
		// shortcut: Paste copies to the clipboard and hides the panel; synthetic
		// Ctrl+V into the previous app is not wired yet.
		if run.l.copyText != nil {
			run.l.copyText(ev.Text)
		}
		run.l.hide()
	case ext.EventOpen:
		if ev.URL != "" {
			if err := mygo.Shell.OpenExternal(ev.URL); err != nil {
				log.Print(err)
			}
		}
		run.l.hide()
	case ext.EventClose:
		run.l.hide()
	case ext.EventDone:
		run.close()
		if run.screen != nil && run.l.topScreen() == run.screen {
			run.l.pop()
		}
	}
}

func (run *extRun) sendRaw(line string) {
	if run.closed.Load() {
		return
	}
	run.session.Host.Send(line)
}

func (run *extRun) sendAction(handler string) {
	if handler == "" {
		return
	}
	run.sendRaw(ext.RequestAction(handler))
}

func (run *extRun) sendActionArgs(handler, argJSON string) {
	if handler == "" {
		return
	}
	run.sendRaw(ext.RequestActionArgs(handler, "["+argJSON+"]"))
}

func (run *extRun) activateRow(row ext.RowItem) {
	if row.LinkURL != "" {
		if err := mygo.Shell.OpenExternal(row.LinkURL); err != nil {
			log.Print(err)
		}
		return
	}
	if action := ext.PrimaryAction(row.Actions); action != nil {
		run.sendAction(action.Handler)
	}
}

func (run *extRun) activateKey(key string) {
	idx, err := strconv.Atoi(key)
	if err != nil {
		return
	}
	view := run.session.View
	if idx < 0 || idx >= len(view.Rows) {
		return
	}
	row := view.Rows[idx]
	if row.Header {
		return
	}
	if view.Kind == ext.ViewForm && row.FormField >= 0 && row.FormField < len(view.Fields) {
		run.activateFormField(row.FormField)
		return
	}
	run.activateRow(row)
}

func (run *extRun) activateFormField(i int) {
	view := run.session.View
	if i < 0 || i >= len(view.Fields) {
		return
	}
	field := view.Fields[i]
	switch field.Type {
	case "checkbox":
		run.sendActionArgs(field.Handler, strconv.FormatBool(field.Value != "true"))
	case "dropdown":
		if len(field.Options) == 0 {
			return
		}
		next := field.Options[0].Value
		for j, option := range field.Options {
			if option.Value == field.Value && j+1 < len(field.Options) {
				next = field.Options[j+1].Value
				break
			}
		}
		run.sendActionArgs(field.Handler, ext.Quote(next))
	default:
		if run.ui != nil && i < len(run.ui.fieldFocus) && run.ui.fieldFocus[i] != nil {
			run.ui.fieldFocus[i]()
		}
	}
}

func (run *extRun) submitForm() {
	actions := run.session.View.FormActions
	if action := ext.PrimaryAction(actions); action != nil {
		run.sendAction(action.Handler)
	}
}

func (run *extRun) fieldChanged(idx int, value string, isBool bool) {
	u := run.ui
	if u == nil || idx < 0 || idx >= len(u.fieldHost) {
		return
	}
	if u.fieldHost[idx] == value {
		return
	}
	u.fieldHost[idx] = value
	var field ext.FormField
	if idx < len(run.session.View.Fields) {
		field = run.session.View.Fields[idx]
	} else if idx < len(u.fields) {
		field = u.fields[idx]
	}
	arg := value
	if !isBool {
		arg = ext.Quote(value)
	}
	run.sendActionArgs(field.Handler, arg)
}

func (run *extRun) textKey(k ui.TextKey) bool {
	u := run.ui
	if u == nil {
		return false
	}
	if u.menuOpen.Peek() {
		switch k.Key {
		case ui.KeyUp:
			run.moveMenu(-1)
			return true
		case ui.KeyDown:
			run.moveMenu(1)
			return true
		case ui.KeyEnter:
			run.runMenuAction(u.menuIdx.Peek())
			return true
		case ui.KeyEscape:
			run.closeMenu()
			return true
		}
	}
	if run.session.View.Kind == ext.ViewGrid {
		switch k.Key {
		case ui.KeyLeft:
			run.moveGrid(-1, 0)
			return true
		case ui.KeyRight:
			run.moveGrid(1, 0)
			return true
		case ui.KeyUp:
			run.moveGrid(0, -1)
			return true
		case ui.KeyDown:
			run.moveGrid(0, 1)
			return true
		}
	}
	return false
}

func (run *extRun) screenItems(string) []result {
	if run.session.Status() != "" {
		return nil
	}
	view := run.session.View
	var out []result
	for _, idx := range run.session.Display {
		if idx < 0 || idx >= len(view.Rows) {
			continue
		}
		row := view.Rows[idx]
		if row.Header {
			continue
		}
		key := strconv.Itoa(idx)
		action := ""
		if row.LinkURL != "" {
			action = "Open Link"
		} else if a := ext.PrimaryAction(row.Actions); a != nil {
			action = a.Title
		}
		idxKey := key
		out = append(out, result{
			key:      key,
			kind:     kindItem,
			title:    row.Title,
			right:    row.Detail,
			action:   action,
			keepOpen: true,
			run: func() error {
				if run.ui != nil && run.ui.menuOpen.Peek() {
					run.runMenuAction(run.ui.menuIdx.Peek())
					return nil
				}
				run.activateKey(idxKey)
				return nil
			},
		})
	}
	return out
}
