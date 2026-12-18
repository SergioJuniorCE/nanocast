// Quick actions feature glue: palette commands, selection capture polling,
// AI transform streaming and the floating Replace/Copy result panel.
package main

import (
	"strings"
	"time"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

func init() {
	registerFeature(feature{
		name:     "quick-actions",
		commands: quickActionCommands,
	})
}

func quickActionSettingEnabled() bool {
	return quickActionEnabled(settingString("QuickActions", "enabled", ""))
}

func applyQuickActionSettings(l *launcher) {
	if quickActionSettingEnabled() {
		return
	}
	// C++ cancelQuickAction(): restore a borrowed clipboard, drop any late
	// reply and close a result panel still open.
	if qaRun.lease.Active {
		endQuickBorrow(qaClipboard(), &qaRun.lease)
	}
	if qaRun.stream != nil {
		qaRun.stream.cancel()
		qaRun.stream = nil
	}
	if qaRun.busy || qaRun.action != nil || qaRun.result != "" || qaPanel.visible() {
		qaRun.busy = false
		qaRun.action = nil
		qaRun.result = ""
		qaRun.generation++
		qaPanel.close()
	}
}

func quickActionCommands(l *launcher) []command {
	aiEnsureRuntime(l)
	if !quickActionSettingEnabled() {
		return nil
	}
	cmds := make([]command, 0, len(quickActions))
	for _, action := range quickActions {
		def := action
		var icon *ui.SVG
		if def.Kind == qaKindAI {
			icon = sparklesIcon
		}
		cmds = append(cmds, command{
			id: def.CommandID, title: def.Title, icon: icon,
			run: func() error {
				runQuickAction(l, def.ID)
				return nil
			},
		})
	}
	return cmds
}

// ---- Floating result panel ----------------------------------------------

type quickActionPanelState struct {
	win       *mygo.Window
	title     *ui.Signal[string]
	result    *ui.Signal[string]
	working   *ui.Signal[bool]
	onReplace func()
	onCopy    func()
	onClose   func()
}

var qaPanel quickActionPanelState

func (p *quickActionPanelState) visible() bool {
	return p.win != nil && !p.win.IsDestroyed()
}

func qaWorkArea(anchor qaPoint) qaRect {
	d := mygo.Screen.DisplayNearestPoint(mygo.Point{X: anchor.X, Y: anchor.Y})
	wa := d.WorkArea
	return qaRect{Left: wa.X, Top: wa.Y, Right: wa.X + wa.Width, Bottom: wa.Y + wa.Height}
}

func (p *quickActionPanelState) show(anchor qaPoint, title, result string, working bool, onReplace, onCopy, onClose func()) {
	if p.visible() {
		p.title.Set(title)
		p.result.Set(result)
		p.working.Set(working)
		p.onReplace, p.onCopy, p.onClose = onReplace, onCopy, onClose
		return
	}
	p.title = ui.NewSignal(title)
	p.result = ui.NewSignal(result)
	p.working = ui.NewSignal(working)
	p.onReplace, p.onCopy, p.onClose = onReplace, onCopy, onClose
	placed := placeQuickPanel(anchor, qaSize{W: 440, H: 240}, qaWorkArea(anchor), 12)
	win := mygo.NewWindow(mygo.WindowOptions{
		Title:           "NanoCast",
		Width:           440,
		Height:          240,
		Position:        &mygo.Point{X: placed.Left, Y: placed.Top},
		Frameless:       true,
		DisableResize:   true,
		DisableMaximize: true,
		DisableMinimize: true,
		AlwaysOnTop:     true,
		SkipTaskbar:     true,
		CornerRadius:    12,
		BackgroundColor: "#1f1f1f",
		Content:         ui.View(p.view),
	})
	p.win = win
	win.OnClose(func(e *mygo.CloseEvent) {
		e.PreventDefault()
		if p.onClose != nil {
			p.onClose()
		} else {
			p.close()
		}
	})
	win.Focus()
}

func (p *quickActionPanelState) setResult(result string) {
	p.working.Set(false)
	p.result.Set(result)
}

func (p *quickActionPanelState) close() {
	if p.win != nil {
		w := p.win
		p.win = nil
		w.Destroy()
	}
	p.title = nil
	p.result = nil
	p.working = nil
	p.onReplace = nil
	p.onCopy = nil
	p.onClose = nil
}

func (p *quickActionPanelState) view() {
	c := ui.Current()
	ncApplyDarkTheme(c)
	closePanel := func() {
		if p.onClose != nil {
			p.onClose()
		} else {
			p.close()
		}
	}
	ui.Shortcut(0, ui.KeyEscape, closePanel)
	ui.Shortcut(0, ui.KeyEnter, func() {
		if p.working != nil && !p.working.Peek() && p.onReplace != nil {
			p.onReplace()
		}
	})
	ui.Shortcut(ui.Cmd, ui.KeyC, func() {
		if p.working != nil && !p.working.Peek() && p.onCopy != nil {
			p.onCopy()
		}
	})
	ui.Column().Style(s.Of(s.Width(s.Fill), s.Height(s.Fill), s.Padding(14), s.Gap(8))).Children(func() {
		ui.Text(p.title).Style(s.Of(s.FontSize(12), s.TextColor(s.Palette.TextMuted), s.SingleLine(true)))
		ui.Box().Style(s.Of(s.Grow(1), s.MinHeight(0))).Children(func() {
			ui.Show(p.working, func() {
				ui.Text("Working...").Style(s.Of(s.FontSize(14), s.TextColor(s.Palette.TextMuted)))
			}, func() {
				ui.ScrollView().Style(s.Of(s.Width(s.Fill), s.Height(s.Fill))).Children(func() {
					ui.Text(p.result).Selectable().Style(s.Of(s.FontSize(14), s.Width(s.Fill), s.Wrap(true)))
				})
			})
		})
		ui.Row().Style(s.Of(s.Direction(s.Horizontal), s.Gap(8), s.Justify(s.End))).Children(func() {
			ui.PrimaryButton("Replace").Disabled(p.working).OnClick(func() {
				if p.onReplace != nil {
					p.onReplace()
				}
			})
			ui.Button("Copy").Disabled(p.working).OnClick(func() {
				if p.onCopy != nil {
					p.onCopy()
				}
			})
			ui.Button("Close").OnClick(closePanel)
		})
	})
}

// ---- Quick action flow ---------------------------------------------------

type quickActionRunState struct {
	action     *quickActionDef
	lease      quickLease
	prevHWND   uintptr
	anchor     qaPoint
	busy       bool
	generation uint64
	stream     *aiStreamHandle
	result     string
}

var qaRun quickActionRunState

func quickActionInfo(message string) {
	_, _ = mygo.Dialog.Message(mygo.MessageOptions{
		Type:    mygo.MessageInfo,
		Title:   "NanoCast",
		Message: message,
	})
}

func runQuickAction(l *launcher, id quickActionID) {
	action := quickActionFind(id)
	if action == nil || qaRun.busy {
		return
	}
	aiEnsureRuntime(l)
	if action.Kind == qaKindAI && !aiEnabled() {
		return
	}
	// A hotkey can run this with the palette hidden: the app in front then
	// is the target, so refresh the capture (it skips NanoCast's own windows).
	l.capturePreviousWindow()
	prev := l.previousWindow()
	if prev == 0 {
		quickActionInfo("Select text in another app first.")
		return
	}
	qaSetForeground(prev)
	clip := qaClipboard()
	qaRun.lease = quickLease{}
	if !beginQuickBorrow(clip, &qaRun.lease) {
		quickActionInfo("NanoCast couldn't read the clipboard.")
		return
	}
	if !qaSendCtrlC() {
		endQuickBorrow(clip, &qaRun.lease)
		quickActionInfo("NanoCast couldn't copy the selection.")
		return
	}
	lease := qaRun.lease
	qaRun.action = action
	qaRun.busy = true
	qaRun.prevHWND = prev
	qaRun.anchor = qaAnchorPoint(prev)
	qaRun.generation++
	qaRun.stream = nil
	gen := qaRun.generation
	go func() {
		var wait quickSequenceWait
		wait.begin(lease.OriginalSequence, qaNowMs())
		state := quickWaiting
		for state == quickWaiting {
			state = wait.poll(clip.Sequence(), qaNowMs())
			if state == quickWaiting {
				time.Sleep(time.Duration(quickPollIntervalMs) * time.Millisecond)
			}
		}
		selection := ""
		copied := false
		if state == quickChanged {
			lease.Copied = true
			lease.CopiedSequence = wait.Sequence
			selection, copied = clip.ReadText()
		}
		endQuickBorrow(clip, &lease)
		mygo.RunOnMain(func() {
			if gen != qaRun.generation {
				return
			}
			qaRun.lease = quickLease{}
			quickActionCaptured(l, action, selection, copied)
		})
	}()
}

func quickActionCaptured(l *launcher, action *quickActionDef, selection string, copied bool) {
	if !copied || selection == "" {
		qaRun.busy = false
		qaRun.action = nil
		quickActionInfo("Select some text first.")
		return
	}
	if !quickAcceptedSelection(selection) {
		qaRun.busy = false
		qaRun.action = nil
		if strings.Trim(selection, " \t\r\n") == "" {
			quickActionInfo("Select some text first.")
		} else {
			quickActionInfo("That selection is too long to work on.")
		}
		return
	}
	if action.Kind == qaKindLocal {
		qaRun.busy = false
		qaRun.action = nil
		deliverQuick(l, action, quickApplyCase(action.ID, selection))
		return
	}
	if !aiEnabled() {
		qaRun.busy = false
		qaRun.action = nil
		return
	}
	qaRun.action = action
	qaRun.result = ""
	qaRun.generation++
	replyGen := qaRun.generation
	qaRun.busy = true
	qaPanel.show(qaRun.anchor, action.Title, "", true,
		func() { quickPanelReplace(l) },
		func() { quickPanelCopy(l) },
		func() { quickPanelClose() })
	request := aiRequest{
		System:   quickInstructions(action.ID, nil),
		Messages: []aiMessage{{Role: "user", Text: quickMessage(action.ID, selection)}},
	}
	var reply strings.Builder
	handle := aiStream(request,
		func(delta string) { reply.WriteString(delta) },
		func(errText string) {
			text := reply.String()
			mygo.RunOnMain(func() {
				if replyGen != qaRun.generation {
					return
				}
				qaRun.stream = nil
				if errText != "" {
					qaRun.busy = false
					qaRun.action = nil
					qaRun.result = ""
					qaPanel.close()
					message := errText
					if message == "" {
						message = "The quick action failed."
					}
					quickActionInfo(message)
					return
				}
				deliverQuick(l, action, text)
			})
		})
	qaRun.stream = handle
}

func deliverQuick(l *launcher, action *quickActionDef, result string) {
	qaRun.busy = false
	qaRun.action = nil
	qaRun.result = result
	if result == "" {
		qaPanel.close()
		qaRun.result = ""
		return
	}
	if qaPanel.visible() {
		qaPanel.setResult(result)
		return
	}
	qaPanel.show(qaRun.anchor, action.Title, result, false,
		func() { quickPanelReplace(l) },
		func() { quickPanelCopy(l) },
		func() { quickPanelClose() })
}

func quickPanelReplace(l *launcher) {
	result := qaRun.result
	if result == "" {
		return
	}
	qaPanel.close()
	qaRun.result = ""
	qaRun.busy = false
	qaRun.action = nil
	prev := qaRun.prevHWND
	if prev == 0 {
		l.copyText(result)
		return
	}
	text := result
	if pasteInto(pasteRequest{l: l, target: prev, text: &text}) {
		return
	}
	l.copyText(result)
	quickActionInfo("The result couldn't replace the selection - copied instead.")
}

func quickPanelCopy(l *launcher) {
	if qaRun.result != "" {
		l.copyText(qaRun.result)
	}
}

func quickPanelClose() {
	qaPanel.close()
	qaRun.result = ""
	if qaRun.action != nil {
		if qaRun.stream != nil {
			qaRun.stream.cancel()
			qaRun.stream = nil
		}
		qaRun.busy = false
		qaRun.action = nil
		qaRun.generation++
	}
}
