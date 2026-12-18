package main

import (
	"errors"
	"log"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

const (
	onboardingWidth, onboardingHeight = 660, 460
	onboardingFooterH                 = 58
)

var (
	onboardingBgColor            = s.Hex("#18181b")
	onboardingTextColor          = s.Hex("#f0f0f3")
	onboardingSubColor           = s.Hex("#8e8e97")
	onboardingDividerColor       = s.Hex("#2a2a2e")
	onboardingCardColor          = s.Hex("#1f1f23")
	onboardingCardEdgeColor      = s.Hex("#29292e")
	onboardingFieldColor         = s.Hex("#28282d")
	onboardingFieldEdgeColor     = s.Hex("#3c3c43")
	onboardingHoverColor         = s.Hex("#33343a")
	onboardingPressedColor       = s.Hex("#3f4047")
	onboardingAccentColor        = s.Hex("#6282ff")
	onboardingAccentHoverColor   = s.Hex("#7390ff")
	onboardingAccentPressedColor = s.Hex("#5573e8")
	onboardingWhiteColor         = s.Hex("#ffffff")
	onboardingErrorColor         = s.Hex("#ff8c78")
	onboardingWarningColor       = s.Hex("#f0be6e")
	onboardingDotColor           = s.Hex("#4e4e56")
	onboardingOrangeColor        = s.Hex("#ff9848")
	onboardingYellowColor        = s.Hex("#f6c440")
	onboardingBlueColor          = s.Hex("#5c9cff")
	onboardingGreenColor         = s.Hex("#48c880")
	onboardingOrangeTile         = s.Hex("#4b3425")
	onboardingYellowTile         = s.Hex("#493e23")
	onboardingBlueTile           = s.Hex("#27354d")
	onboardingGreenTile          = s.Hex("#233f31")
)

var (
	onboardingRootStyle = s.Of(s.Width(s.Fill), s.Height(s.Fill), s.Background(onboardingBgColor))
	onboardingPageStyle = s.Of(
		s.Position(s.Absolute), s.Left(0), s.Top(0),
		s.Width(onboardingWidth), s.Height(onboardingHeight),
	)
	onboardingSecondaryButton = s.Of(
		s.Background(onboardingFieldColor), s.BorderWidth(1), s.BorderColor(onboardingFieldEdgeColor),
		s.TextColor(onboardingTextColor), s.Radius(6), s.Padding(0),
		s.Hover(s.Background(onboardingHoverColor)), s.Pressed(s.Background(onboardingPressedColor)),
	)
	onboardingPrimaryButton = s.Of(
		s.Background(onboardingAccentColor), s.BorderWidth(0), s.TextColor(onboardingWhiteColor),
		s.Radius(6), s.Padding(0),
		s.Hover(s.Background(onboardingAccentHoverColor)), s.Pressed(s.Background(onboardingAccentPressedColor)),
	)
)

var (
	onboardingIconCalculator = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="16" height="20" x="4" y="2" rx="2"/><line x1="8" x2="16" y1="6" y2="6"/><line x1="16" x2="16" y1="14" y2="18"/><path d="M16 10h.01"/><path d="M12 10h.01"/><path d="M8 10h.01"/><path d="M12 14h.01"/><path d="M8 14h.01"/><path d="M12 18h.01"/><path d="M8 18h.01"/></svg>`))
	onboardingIconClipboard  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="8" height="4" x="8" y="2" rx="1"/><path d="M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2"/><path d="M9 12h6"/><path d="M9 16h6"/></svg>`))
	onboardingIconSnippets   = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/><path d="M14 2v6h6"/><path d="M8 13h8"/><path d="M8 17h8"/></svg>`))
	onboardingIconNotes      = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M16 3H5a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h11l5-5V5a2 2 0 0 0-2-2Z"/><path d="M15 21v-4a2 2 0 0 1 2-2h4"/></svg>`))
	onboardingIconExtensions = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="7" height="7" x="3" y="3" rx="1"/><rect width="7" height="7" x="14" y="3" rx="1"/><rect width="7" height="7" x="14" y="14" rx="1"/><rect width="7" height="7" x="3" y="14" rx="1"/></svg>`))
	onboardingIconRooms      = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="20" height="14" x="2" y="3" rx="2"/><line x1="8" x2="16" y1="21" y2="21"/><line x1="12" x2="12" y1="17" y2="21"/></svg>`))
)

type onboardingFeatureCard struct {
	icon *ui.SVG
	tint s.Color
	tile s.Color
	name string
	desc string
}

var onboardingFeatureCards = []onboardingFeatureCard{
	{onboardingIconCalculator, onboardingOrangeColor, onboardingOrangeTile, "Calculator", "Math, units, dates, currency"},
	{onboardingIconClipboard, onboardingOrangeColor, onboardingOrangeTile, "Clipboard History", "Search and paste your copies"},
	{onboardingIconSnippets, onboardingOrangeColor, onboardingOrangeTile, "Snippets", "Expand saved text anywhere"},
	{onboardingIconNotes, onboardingYellowColor, onboardingYellowTile, "Notes", "Markdown notes that float"},
	{onboardingIconExtensions, onboardingBlueColor, onboardingBlueTile, "Extensions", "Run Raycast extensions"},
	{onboardingIconRooms, onboardingGreenColor, onboardingGreenTile, "Rooms", "Save and restore windows"},
}

func onboardingAt(x, y, w, h float32) s.Attr {
	return s.Of(s.Position(s.Absolute), s.Left(x), s.Top(y), s.Width(w), s.Height(h))
}

func onboardingPageTitle(step onboardingStep) string {
	switch step {
	case onboardingImport:
		return "Import from Raycast"
	case onboardingShortcut:
		return "Set Up Your Launcher"
	default:
		return "Welcome to NanoCast"
	}
}

type onboarding struct {
	dataDir string
	deps    onboardingDeps
	win     *mygo.Window
	// closeWindow closes the wizard window; nil in headless tester runs.
	closeWindow func()

	step        *ui.Signal[onboardingStep]
	keys        *ui.Signal[ui.KeyShortcut]
	notice      *ui.Signal[string]
	noticeError *ui.Signal[bool]
	loginOn     *ui.Signal[bool]

	savedHotkey string
	finished    bool

	rec     *ui.ShortcutRecorderElement
	nextBtn ui.Element
}

func newOnboarding(dataDir string, deps onboardingDeps) *onboarding {
	o := &onboarding{
		dataDir:     dataDir,
		deps:        deps,
		step:        ui.NewSignal(onboardingWelcome),
		keys:        ui.NewSignal(ui.KeyShortcut{}),
		notice:      ui.NewSignal(""),
		noticeError: ui.NewSignal(false),
		loginOn:     ui.NewSignal(false),
	}
	o.loadShortcutState()
	return o
}

func (o *onboarding) loadShortcutState() {
	if o.deps == nil {
		return
	}
	text := o.deps.ReadHotkey()
	if k, err := ui.ParseKeyShortcut(text); err == nil {
		o.keys.Set(k)
		o.savedHotkey = k.Accelerator()
	} else {
		o.keys.Set(ui.KeyShortcut{})
		o.savedHotkey = ""
	}
	o.notice.Set(o.deps.HotkeyNotice())
	o.noticeError.Set(false)
	o.loginOn.Set(o.deps.OpenAtLogin())
}

func (o *onboarding) setStep(step onboardingStep) {
	if step == onboardingShortcut {
		o.loadShortcutState()
	}
	o.step.Set(step)
	// The C++ wizard focuses the shortcut field on its page and the
	// primary button elsewhere.
	if step == onboardingShortcut {
		if o.rec != nil {
			o.rec.Focus()
		}
	} else if o.nextBtn.Valid() {
		o.nextBtn.Focus()
	}
}

func (o *onboarding) primary() {
	if o.step.Peek().onboardingIsLast() {
		o.finish()
		if o.closeWindow != nil {
			o.closeWindow()
		}
		return
	}
	o.setStep(o.step.Peek().onboardingNext())
}

func (o *onboarding) close() {
	o.finish()
	if o.closeWindow != nil {
		o.closeWindow()
	}
}

func (o *onboarding) finish() {
	if o.finished {
		return
	}
	o.finished = true
	if o.dataDir != "" {
		onboardingFinish(o.dataDir)
	}
	if o.deps != nil {
		o.deps.Closed()
	}
}

func (o *onboarding) setNotice(text string, isError bool) {
	o.notice.Set(text)
	o.noticeError.Set(isError)
}

func (o *onboarding) saveHotkey(text string) string {
	if o.deps == nil {
		return ""
	}
	return o.deps.SaveHotkey(text)
}

func (o *onboarding) runRaycastImport(path string) error {
	if o.deps == nil {
		return nil
	}
	return o.deps.ImportRaycast(path)
}

func (o *onboarding) newRecorder() *ui.ShortcutRecorderElement {
	rec := ui.ShortcutRecorder(o.keys)
	rec.Placeholder("Press a shortcut")
	rec.Label("Launcher shortcut")
	rec.Validate(func(k ui.KeyShortcut) error {
		text := k.Accelerator()
		if msg := o.saveHotkey(text); msg != "" {
			o.setNotice(msg, true)
			return errors.New(msg)
		}
		o.savedHotkey = text
		notice := ""
		if o.deps != nil {
			notice = o.deps.HotkeyNotice()
		}
		o.setNotice(notice, false)
		return nil
	})
	rec.OnChange(func() {
		text := o.keys.Peek().Accelerator()
		if text == o.savedHotkey {
			return
		}
		if msg := o.saveHotkey(text); msg != "" {
			o.setNotice(msg, true)
			if k, err := ui.ParseKeyShortcut(o.savedHotkey); err == nil {
				o.keys.Set(k)
			} else {
				o.keys.Set(ui.KeyShortcut{})
			}
			return
		}
		o.savedHotkey = text
		notice := ""
		if o.deps != nil {
			notice = o.deps.HotkeyNotice()
		}
		o.setNotice(notice, false)
	})
	return rec
}

func (o *onboarding) view() {
	c := ui.Current()
	t := *ui.DarkTheme()
	t.Background = onboardingBgColor
	t.Surface = onboardingFieldColor
	t.SurfaceHover = onboardingHoverColor
	t.SurfacePressed = onboardingPressedColor
	t.Border = onboardingFieldEdgeColor
	t.Text = onboardingTextColor
	t.TextMuted = onboardingSubColor
	t.Accent = onboardingAccentColor
	t.AccentHover = onboardingAccentHoverColor
	t.AccentPressed = onboardingAccentPressedColor
	t.AccentText = onboardingWhiteColor
	t.Danger = onboardingErrorColor
	t.Warning = onboardingWarningColor
	t.Focus = onboardingAccentColor
	t.Radius = 6
	t.FontSize = 14
	c.SetTheme(&t)

	ui.Shortcut(0, ui.KeyEscape, o.close)
	ui.Shortcut(0, ui.KeyEnter, o.primary)

	ui.Box().Style(onboardingRootStyle).Children(func() {
		ui.Row().Style(onboardingAt(30, 44, 600, 38), s.Justify(s.Center)).Children(func() {
			ui.Text(func() string { return onboardingPageTitle(o.step.Get()) }).Style(
				s.FontSize(26), s.FontWeight(s.Semibold),
				s.TextColor(onboardingTextColor), s.SingleLine(true),
			)
		})

		ui.Show(func() bool { return o.step.Get() == onboardingWelcome }, o.welcomePage)
		ui.Show(func() bool { return o.step.Get() == onboardingImport }, o.importPage)
		ui.Show(func() bool { return o.step.Get() == onboardingShortcut }, o.shortcutPage)

		footerTop := float32(onboardingHeight - onboardingFooterH)
		ui.Box().Style(onboardingAt(0, footerTop, onboardingWidth, 1), s.Background(onboardingDividerColor))
		ui.Row().Style(onboardingAt(0, footerTop, onboardingWidth, onboardingFooterH),
			s.Justify(s.Center), s.Align(s.Center), s.Gap(6)).Children(func() {
			for i := onboardingStep(0); i < onboardingStepCount; i++ {
				i := i
				ui.Box().Style(
					s.Width(func() s.Length {
						if o.step.Get() == i {
							return s.Px(18)
						}
						return s.Px(6)
					}),
					s.Height(4), s.Radius(2),
					s.Background(func() s.Color {
						if o.step.Get() == i {
							return onboardingAccentColor
						}
						return onboardingDotColor
					}),
				)
			}
		})

		ui.Show(func() bool { return o.step.Get() != onboardingWelcome }, func() {
			ui.Box().Style(onboardingPageStyle).Children(func() {
				ui.Button("Back").Style(onboardingSecondaryButton, onboardingAt(24, 416, 80, 30)).OnClick(func() {
					o.setStep(o.step.Peek().onboardingPrevious())
				})
			})
		})
		ui.Show(func() bool { return o.step.Get().onboardingShowsSkip() }, func() {
			ui.Box().Style(onboardingPageStyle).Children(func() {
				ui.Button("Skip").Style(onboardingSecondaryButton, onboardingAt(452, 416, 72, 30)).OnClick(func() {
					o.setStep(o.step.Peek().onboardingNext())
				})
			})
		})

		o.nextBtn = ui.PrimaryButton(func() string {
			if o.step.Get().onboardingIsLast() {
				return "Get Started"
			}
			return "Next"
		}).Style(onboardingPrimaryButton, onboardingAt(532, 416, 104, 30)).OnClick(o.primary).AutoFocus()
	})
}

func (o *onboarding) welcomePage() {
	ui.Box().Style(onboardingPageStyle).Children(func() {
		ui.Text("Everything on your PC, one keystroke away.").Style(
			onboardingAt(50, 88, 560, 42), s.FontSize(14),
			s.TextColor(onboardingSubColor), s.TextAlign(s.Center), s.SingleLine(true),
		)
		for i, f := range onboardingFeatureCards {
			f := f
			x := float32(40 + (i%2)*(282+16))
			y := float32(154 + (i/2)*(58+10))
			ui.Row().Style(
				onboardingAt(x, y, 282, 58), s.Padding(0, 12), s.Gap(10), s.Align(s.Center),
				s.Background(onboardingCardColor), s.BorderWidth(1), s.BorderColor(onboardingCardEdgeColor), s.Radius(10),
			).Children(func() {
				ui.Box().Style(
					s.Width(32), s.Height(32), s.Radius(8), s.Background(f.tile),
					s.Align(s.Center), s.Justify(s.Center),
				).Children(func() {
					ui.Icon(f.icon).Style(s.Width(18), s.Height(18), s.TextColor(f.tint))
				})
				ui.Column().Style(s.Grow(1), s.Gap(1)).Children(func() {
					ui.Text(f.name).Style(s.FontSize(13), s.FontWeight(s.Semibold),
						s.TextColor(onboardingTextColor), s.SingleLine(true))
					ui.Text(f.desc).Style(s.FontSize(12), s.TextColor(onboardingSubColor), s.SingleLine(true))
				})
			})
		}
	})
}

func (o *onboarding) importPage() {
	ui.Box().Style(onboardingPageStyle).Children(func() {
		ui.Text("Bring your shortcuts, favorites and clipboard history along.\nOptional — you can import later from the launcher.").
			Style(onboardingAt(50, 88, 560, 42), s.FontSize(14),
				s.TextColor(onboardingSubColor), s.TextAlign(s.Center), s.LineHeight(1.25))
		ui.Button("Import from Raycast...").Style(onboardingSecondaryButton, onboardingAt(225, 206, 210, 36)).OnClick(func() {
			if err := o.runRaycastImport(""); err != nil {
				log.Printf("onboarding: import Raycast: %v", err)
			}
		})
		ui.Text("The import flow opens beside this window and brings quicklinks, snippets,\naliases, favorites, hotkeys and clipboard history.").
			Style(onboardingAt(60, 258, 540, 44), s.FontSize(12),
				s.TextColor(onboardingSubColor), s.TextAlign(s.Center), s.LineHeight(1.25))
	})
}

func (o *onboarding) shortcutPage() {
	ui.Box().Style(onboardingPageStyle).Children(func() {
		ui.Text("Choose the shortcut that opens NanoCast from anywhere.").Style(
			onboardingAt(50, 88, 560, 42), s.FontSize(14),
			s.TextColor(onboardingSubColor), s.TextAlign(s.Center), s.SingleLine(true),
		)
		o.rec = o.newRecorder()
		o.rec.Style(onboardingAt(200, 132, 260, 36), s.Align(s.Stretch), s.Padding(0))
		o.rec.Focus()

		ui.Show(func() bool { return o.notice.Get() != "" }, func() {
			ui.Box().Style(onboardingPageStyle).Children(func() {
				ui.Text(func() string { return o.notice.Get() }).Style(
					onboardingAt(50, 176, 560, 34), s.FontSize(12), s.TextAlign(s.Center),
					s.LineHeight(1.25),
					s.TextColor(func() s.Color {
						if o.noticeError.Get() {
							return onboardingErrorColor
						}
						return onboardingWarningColor
					}),
				)
			})
		})

		ui.Button("Try it").Style(onboardingSecondaryButton, onboardingAt(282, 220, 96, 32)).OnClick(func() {
			if o.deps != nil {
				o.deps.TryHotkey()
			}
		})

		ui.Column().Style(onboardingAt(130, 272, 400, 42), s.Gap(3), s.Justify(s.Center)).Children(func() {
			ui.Switch(o.loginOn, "Launch at login").
				Style(s.Width(s.Fill), s.Reverse(true), s.Justify(s.SpaceBetween), s.Gap(0)).
				OnChange(func() {
					on := o.loginOn.Peek()
					if o.deps != nil {
						if err := o.deps.SetOpenAtLogin(on); err != nil {
							log.Printf("onboarding: set open at login: %v", err)
						}
					}
				})
			ui.Text("Open NanoCast in the background when you sign in.").Style(
				s.FontSize(12), s.TextColor(onboardingSubColor), s.SingleLine(true))
		})
	})
}
