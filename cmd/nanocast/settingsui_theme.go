package main

import (
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

// applySUITheme gives the Settings and list editor windows the palette's dark
// look without changing main.go's view.
func applySUITheme(c *ui.Context) {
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
	t.Focus = s.Hex("#6b8afd")
	t.Radius = 8
	t.FontSize = 14
	c.SetTheme(&t)
}
