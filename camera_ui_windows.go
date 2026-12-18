//go:build windows

package main

import (
	"image"
	"log"
	"time"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

var (
	cameraActive *cameraSession
	cameraIcon   = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M14.5 4h-5L7 7H4a2 2 0 0 0-2 2v9a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2V9a2 2 0 0 0-2-2h-3l-2.5-3z"/><circle cx="12" cy="13" r="3"/></svg>`))
)

func init() {
	registerFeature(feature{
		name: "camera",
		commands: func(l *launcher) []command {
			if !cameraLoadEnabled(l.configDir) {
				return nil
			}
			return []command{{
				id:       "nanocast:camera",
				title:    "Camera",
				keywords: "camera webcam photo picture",
				icon:     cameraIcon,
				run: func() error {
					cameraOpen(l)
					return nil
				},
			}}
		},
	})
}

func (c *cameraSession) isLive() bool {
	return c.status == cameraStatusOk && c.reader != 0
}

func (c *cameraSession) statusLabel() string {
	if c.status == cameraStatusOk {
		return "Starting camera..."
	}
	return cameraMessage(c.status)
}

func (c *cameraSession) requestClose() {
	if c.win != nil {
		c.win.Close()
	}
}

func cameraShowMessage(kind mygo.MessageType, text string) {
	if _, err := mygo.Dialog.Message(mygo.MessageOptions{
		Type:    kind,
		Title:   "NanoCast Camera",
		Message: text,
	}); err != nil {
		log.Printf("camera: %v", err)
	}
}

func cameraTakePhoto(c *cameraSession) {
	if c == nil || c.status != cameraStatusOk || c.display.width <= 0 || c.display.height <= 0 {
		return
	}
	photo, ok := cameraCaptureFullRes(c)
	if !ok || photo.width <= 0 || photo.height <= 0 {
		cameraShowMessage(mygo.MessageError, "Couldn't take the photo.")
		return
	}
	pngData, ok := cameraEncodePng(photo)
	if !ok {
		cameraShowMessage(mygo.MessageError, "Couldn't take the photo.")
		return
	}
	when := time.Now()
	dir := cameraPicturesDir()
	_, saved := cameraSavePng(dir, when, photo)
	copied := true
	if err := mygo.Clipboard.WriteImage(pngData); err != nil {
		copied = false
	}
	warning := ""
	if !saved {
		shown := dir
		if shown == "" {
			shown = `Pictures\NanoCast`
		}
		warning = "The photo could not be saved to " + shown + "."
	}
	if !copied {
		if warning != "" {
			warning += "\n"
		}
		warning += "The photo could not be copied to the clipboard."
	}
	if warning != "" {
		cameraShowMessage(mygo.MessageWarning, warning)
	}
	if saved || copied {
		c.requestClose()
	}
}

func (c *cameraSession) view() {
	ctx := ui.Current()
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
	ctx.SetTheme(&t)

	ui.Shortcut(0, ui.KeyEscape, func() { c.requestClose() })
	ui.Shortcut(0, ui.KeyEnter, func() { cameraTakePhoto(c) })
	ui.Shortcut(0, ui.KeySpace, func() { cameraTakePhoto(c) })

	ui.Column().Style(
		s.Width(s.Fill),
		s.Height(s.Fill),
		s.Background(s.Hex("#1f1f1f")),
	).Children(func() {
		ui.Box().Style(
			s.Grow(1),
			s.Height(0),
			s.Width(s.Fill),
			s.Background(s.Hex("#000000")),
			s.Align(s.Center),
			s.Justify(s.Center),
		).Children(func() {
			ui.Show(func() bool {
				c.tick.Get()
				return c.isLive() && c.display.width > 0 && c.display.height > 0
			}, func() {
				ui.Image(c.bitmap).Style(s.Width(s.Fill), s.Height(s.Fill))
			}, func() {
				ui.Text(func() string {
					c.tick.Get()
					return c.statusLabel()
				}).Style(
					s.FontSize(15),
					s.TextColor(s.Hex("#8e8e93")),
					s.TextAlign(s.Center),
					s.Padding(32),
				)
			})
		})
		ui.Row().Style(
			s.Direction(s.Horizontal),
			s.Height(56),
			s.Width(s.Fill),
			s.PaddingX(16),
			s.Gap(8),
			s.Align(s.Center),
			s.Background(s.Hex("#1f1f1f")),
		).Children(func() {
			ui.Show(func() bool {
				c.tick.Get()
				return c.isLive()
			}, func() {
				ui.Button("Mirror").Style(
					s.Height(32),
					s.Dynamic(func() s.Attr {
						c.tick.Get()
						if c.mirrored {
							return s.Background(s.RGBA(62, 62, 70, 1))
						}
						return s.Attr{}
					}),
				).OnClick(func() { cameraToggleMirror(c) })
				ui.Show(func() bool {
					c.tick.Get()
					return len(c.devices) > 1
				}, func() {
					ui.Button("Switch Camera").Style(s.Height(32)).OnClick(func() { cameraSwitchDevice(c) })
				})
			})
			ui.Box().Style(s.Grow(1))
			ui.Show(func() bool {
				c.tick.Get()
				return c.isLive()
			}, func() {
				ui.PrimaryButton("Take Photo").Style(s.Height(32)).OnClick(func() { cameraTakePhoto(c) })
			})
			ui.Button("Close").Style(s.Height(32)).OnClick(func() { c.requestClose() })
		})
	})
}

func cameraOpen(l *launcher) {
	if cameraActive != nil {
		if cameraActive.win != nil {
			cameraActive.win.Show()
			cameraActive.win.Focus()
		}
		return
	}
	c := &cameraSession{mirrored: true, status: cameraStatusOk}
	c.comInit = camCoInitializeMain()
	if ok, badHR := camMFStartup(); !ok {
		c.status = cameraClassify(badHR)
		if c.status == cameraStatusOk {
			c.status = cameraStatusFailed
		}
	} else {
		c.mfStarted = true
		devices, badHR := cameraEnumDevices()
		if int32(badHR) < 0 {
			c.status = cameraClassify(badHR)
			if c.status == cameraStatusOk {
				c.status = cameraStatusFailed
			}
		} else {
			c.devices = devices
			if len(devices) == 0 {
				c.status = cameraStatusNoCamera
			} else {
				cameraOpenDevice(c, 0)
			}
		}
	}
	c.tick = ui.NewSignal(0)
	c.bitmap = ui.NewBitmap(image.NewRGBA(image.Rect(0, 0, 1, 1)))
	d := mygo.Screen.DisplayNearestPoint(mygo.Screen.CursorScreenPoint())
	work := d.WorkArea
	const w, h = 560, 420
	x := work.X + (work.Width-w)/2
	y := work.Y + (work.Height-h)/2
	c.win = mygo.NewWindow(mygo.WindowOptions{
		Title:           "NanoCast Camera",
		Width:           w,
		Height:          h,
		Position:        &mygo.Point{X: x, Y: y},
		MinWidth:        420,
		MinHeight:       320,
		AlwaysOnTop:     true,
		BackgroundColor: "#1f1f1f",
		Content:         ui.View(func() { c.view() }),
	})
	cameraActive = c
	c.win.OnClose(func(*mygo.CloseEvent) { cameraCleanup(c) })
	c.win.OnClosed(func() {
		cameraCleanup(c)
		if c.bitmap != nil {
			c.bitmap.ReleasePixels()
			c.bitmap = nil
		}
		if cameraActive == c {
			cameraActive = nil
		}
	})
	if c.status == cameraStatusOk && c.reader != 0 {
		cameraStartWorker(c)
	}
	c.win.Show()
	c.win.Focus()
}
