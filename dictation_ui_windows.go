//go:build windows

package main

import (
	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

// dictationPanel is the small topmost floating indicator: status line, live
// transcript, Enter finishes, Esc cancels. Resources exist only while open.
type dictationIndicator struct {
	win      *mygo.Window
	status   *ui.Signal[string]
	text     *ui.Signal[string]
	onFinish func()
	onCancel func()
}

func (p *dictationIndicator) visible() bool { return p.win != nil }

func (p *dictationIndicator) show(status, text string, onFinish, onCancel func()) {
	p.onFinish = onFinish
	p.onCancel = onCancel
	if p.win != nil {
		p.status.Set(status)
		p.text.Set(text)
		return
	}
	p.status = ui.NewSignal(status)
	p.text = ui.NewSignal(text)
	d := mygo.Screen.DisplayNearestPoint(mygo.Screen.CursorScreenPoint())
	work := d.WorkArea
	const width, height = 480, 108
	x := work.X + (work.Width-width)/2
	y := work.Y + work.Height - work.Height/10 - height/2
	if y < work.Y {
		y = work.Y
	}
	if y+height > work.Y+work.Height {
		y = work.Y + work.Height - height
	}
	p.win = mygo.NewWindow(mygo.WindowOptions{
		Title:           "NanoCast Dictation",
		Width:           width,
		Height:          height,
		Position:        &mygo.Point{X: x, Y: y},
		Frameless:       true,
		DisableResize:   true,
		DisableMove:     true,
		AlwaysOnTop:     true,
		SkipTaskbar:     true,
		Panel:           true,
		BackgroundColor: "#1f1f1f",
		CornerRadius:    12,
		Content:         ui.View(p.view),
	})
	win := p.win
	win.OnClose(func(e *mygo.CloseEvent) {
		if p.win == win {
			e.PreventDefault()
			if p.onCancel != nil {
				p.onCancel()
			}
		}
	})
	win.Show()
	win.Focus()
}

func (p *dictationIndicator) update(status, text string) {
	if p.win == nil {
		return
	}
	p.status.Set(status)
	p.text.Set(text)
}

func (p *dictationIndicator) close() {
	win := p.win
	p.win = nil
	if win != nil {
		win.Destroy()
	}
	p.status = nil
	p.text = nil
	p.onFinish = nil
	p.onCancel = nil
}

func (p *dictationIndicator) view() {
	statusSig, textSig := p.status, p.text
	c := ui.Current()
	t := *ui.DarkTheme()
	t.Background = s.Hex("#1f1f1f")
	t.Surface = s.Hex("#2a2a2c")
	t.Border = s.RGBA(255, 255, 255, 0.08)
	t.Text = s.Hex("#f5f5f5")
	t.TextMuted = s.Hex("#8e8e93")
	t.Focus = s.Transparent
	c.SetTheme(&t)

	ui.Shortcut(0, ui.KeyEnter, func() {
		if p.onFinish != nil {
			p.onFinish()
		}
	})
	ui.Shortcut(0, ui.KeyEscape, func() {
		if p.onCancel != nil {
			p.onCancel()
		}
	})
	ui.Column().Style(
		s.Width(s.Fill),
		s.Height(s.Fill),
		s.Padding(16),
		s.Gap(4),
		s.Background(s.Hex("#1f1f1f")),
	).Children(func() {
		ui.Text(func() string { return statusSig.Get() }).
			Style(s.FontSize(13), s.TextColor(s.Hex("#8e8e93")))
		ui.Text(func() string { return textSig.Get() }).
			Style(s.FontSize(16), s.TextColor(s.Hex("#f5f5f5")), s.Wrap(true), s.MaxLines(2))
	})
}

func dictationIndicatorStatus(phase dictationPhase) string {
	if phase == dictationStopping {
		return "Finishing..."
	}
	return "Listening \u2014 Enter to finish, Esc to cancel"
}
