package main

import (
	"log"
	"runtime"
	"strings"

	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

var (
	pageStyle = s.Of(s.Width(s.Fill), s.Height(s.Fill))

	searchRowStyle  = s.Of(s.Direction(s.Horizontal), s.Padding(16, 18), s.Gap(12), s.Align(s.Center))
	searchIconStyle = s.Of(s.Width(18), s.Height(18), s.NoShrink(true), s.TextColor(s.Palette.TextMuted))
	inputStyle      = s.Of(
		s.Grow(1), s.FontSize(17), s.Background(s.Transparent),
		s.BorderColor(s.Transparent), s.Focused(s.BorderColor(s.Transparent)),
	)
	resultsStyle    = s.Of(s.Grow(1), s.Height(0))
	listStyle       = s.Of(s.Grow(1), s.Padding(6), s.Background(s.Transparent))
	emptyStateStyle = s.Of(
		s.Position(s.Absolute), s.Top(0), s.Right(0), s.Bottom(0), s.Left(0),
		s.Align(s.Center), s.Justify(s.Center), s.Gap(6), s.Padding(20),
	)
	emptyIconStyle  = s.Of(s.Width(32), s.Height(32), s.TextColor(s.Palette.TextMuted), s.Opacity(0.55))
	emptyTitleStyle = s.Of(s.FontSize(14), s.FontWeight(s.Semibold), s.TextColor(s.Palette.Text))
	emptyHintStyle  = s.Of(s.FontSize(12), s.TextColor(s.Palette.TextMuted), s.TextAlign(s.Center))

	calcWrapStyle     = s.Of(s.Padding(4, 8), s.Width(s.Fill))
	calcCardStyle     = s.Of(s.Direction(s.Horizontal), s.Align(s.Center), s.Height(140), s.Width(s.Fill), s.Radius(16), s.Background(s.Palette.Surface), s.BorderWidth(1), s.BorderColor(s.Palette.Border))
	calcCardSelStyle  = s.Of(calcCardStyle, s.Background(s.Palette.SurfaceHover), s.BorderColor(s.Palette.Accent))
	calcHalfStyle     = s.Of(s.Grow(1), s.Align(s.Center), s.Justify(s.Center), s.Gap(10))
	calcBigStyle      = s.Of(s.FontSize(22), s.FontWeight(s.Semibold), s.SingleLine(true), s.TextAlign(s.Center), s.TextColor(s.Palette.Text))
	calcChipStyle     = s.Of(s.Padding(2, 10), s.Radius(11), s.Background(s.RGBA(255, 255, 255, 0.08)))
	calcChipTextStyle = s.Of(s.FontSize(11), s.TextColor(s.Palette.TextMuted))
	calcNoteStyle     = s.Of(s.FontSize(11), s.TextColor(s.Palette.TextMuted), s.SingleLine(true))
	calcVDividerStyle = s.Of(s.Width(1), s.Height(108), s.Background(s.Palette.Border), s.NoShrink(true))

	footerStyle        = s.Of(s.Direction(s.Horizontal), s.Padding(8, 16), s.Gap(10), s.Align(s.Center))
	footerActionsStyle = s.Of(s.Direction(s.Horizontal), s.Gap(6), s.Align(s.Center), s.Padding(3, 6), s.Radius(6))
	hintStyle          = s.Of(s.FontSize(11), s.TextColor(s.Palette.TextMuted))
	actionStyle        = s.Of(s.FontSize(12), s.FontWeight(s.Semibold))
	keycapStyle        = s.Of(
		s.Padding(1, 7), s.Radius(5), s.Background(s.Palette.Surface),
		s.BorderWidth(1), s.BorderColor(s.Palette.Border),
	)
	keycapTextStyle = s.Of(s.FontSize(11), s.TextColor(s.Palette.TextMuted))
	vDividerStyle   = s.Of(s.Width(1), s.Height(14), s.Background(s.Palette.Border))

	rowStyle = s.Of(
		s.Direction(s.Horizontal), s.Padding(0, 10), s.Gap(10), s.Align(s.Center),
		s.Radius(8), s.Width(s.Fill), s.Height(38),
		s.Hover(s.Background(s.RGBA(255, 255, 255, 0.05))),
	)
	rowSelectedStyle = s.Of(
		rowStyle, s.Background(s.RGBA(255, 255, 255, 0.10)),
		s.Hover(s.Background(s.RGBA(255, 255, 255, 0.10))),
	)
	listRowStyle = s.Of(s.Width(s.Fill), s.Padding(0), s.Background(s.Transparent))
	sectionStyle = s.Of(s.Padding(10, 12, 4, 12), s.FontSize(11), s.FontWeight(s.Medium), s.TextColor(s.Palette.TextMuted))

	breadcrumbStyle = s.Of(s.Padding(2, 8), s.Radius(6), s.FontSize(12), s.Background(s.Palette.Surface), s.NoShrink(true))

	rowIconStyle = s.Of(s.Width(iconSize), s.Height(iconSize), s.NoShrink(true))
	rowSVGStyle  = s.Of(s.Width(18), s.Height(18), s.NoShrink(true), s.TextColor(s.Palette.TextMuted))
	rowTitle     = s.Of(s.Grow(1), s.SingleLine(true), s.FontSize(14))
	rowRight     = s.Of(s.FontSize(12), s.TextColor(s.Palette.TextMuted), s.NoShrink(true))
	rowKeysStyle = s.Of(s.Direction(s.Horizontal), s.Gap(4), s.Align(s.Center), s.NoShrink(true))
)

func (l *launcher) view() {
	c := ui.Current()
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
	t.Focus = s.Transparent // the palette has no focus ring around its search field
	t.Radius = 8
	t.FontSize = 14
	c.SetTheme(&t)

	l.results = ui.NewMemoFunc(l.filterResults, resultsEqual)
	l.actionShown = ui.NewMemoFunc(func() []actionMenuEntry {
		return filterActions(l.actionEntries.Get(), l.actionQuery.Get())
	}, actionEntriesEqual)
	// Keep the chosen row when it is still in the results (a silent app
	// refresh, a new ranking); when it disappeared (a query change), fall
	// back to the first result.
	ui.WatchFunc(l.results.Get, func(rs, _ []result) {
		if cur := l.chosen.Peek(); cur != "" && selectableIndex(rs, cur) >= 0 {
			return
		}
		l.chosen.Set(firstSelectable(rs))
	}, resultsEqual)

	vibrant := c.Vibrancy()
	c.Root().Style(s.Dynamic(func() s.Attr {
		if vibrant.Get() {
			return s.Background(s.Transparent) // the material shows through
		}
		return s.Attr{}
	}))

	// An Escape left to the panel clears the query, or hides the panel.
	ui.Shortcut(0, ui.KeyEscape, func() {
		if l.actionOpen.Peek() {
			l.closeActionMenu()
			return
		}
		switch {
		case l.query.Peek() != "":
			l.resetQuery()
		case l.pop():
		default:
			l.hide()
		}
	})
	ui.Shortcut(0, ui.KeyDown, func() {
		if l.actionOpen.Peek() {
			l.moveAction(1)
			return
		}
		l.move(1)
	})
	ui.Shortcut(0, ui.KeyUp, func() {
		if l.actionOpen.Peek() {
			l.moveAction(-1)
			return
		}
		l.move(-1)
	})
	ui.Shortcut(0, ui.KeyPageDown, func() {
		if !l.actionOpen.Peek() {
			l.move(9)
		}
	})
	ui.Shortcut(0, ui.KeyPageUp, func() {
		if !l.actionOpen.Peek() {
			l.move(-9)
		}
	})
	ui.Shortcut(0, ui.KeyTab, func() {
		if !l.screenKey(0, ui.KeyTab) {
			l.quickAITab()
		}
	})
	ui.Shortcut(ui.Shift, ui.KeyTab, func() { l.screenKey(ui.Shift, ui.KeyTab) })
	ui.Shortcut(0, ui.KeyEnter, func() {
		if l.actionOpen.Peek() {
			l.runSelectedAction()
			return
		}
		l.open()
	})
	ui.Shortcut(ui.Ctrl, ui.KeyK, l.toggleActionMenu)
	ui.Shortcut(ui.Cmd, ui.KeyQ, l.quit)
	// Screen-specific extras: clipboard pins Ctrl+1–0, copy-only Ctrl+Enter,
	// pin Ctrl+P and delete Ctrl+Shift+Delete.
	ui.Shortcut(ui.Ctrl, ui.KeyEnter, func() { l.screenKey(ui.Ctrl, ui.KeyEnter) })
	ui.Shortcut(ui.Ctrl, ui.KeyP, func() { l.screenKey(ui.Ctrl, ui.KeyP) })
	ui.Shortcut(ui.Ctrl|ui.Shift, ui.KeyDelete, func() { l.screenKey(ui.Ctrl|ui.Shift, ui.KeyDelete) })
	for _, k := range []ui.Key{ui.Key0, ui.Key1, ui.Key2, ui.Key3, ui.Key4, ui.Key5, ui.Key6, ui.Key7, ui.Key8, ui.Key9} {
		ui.Shortcut(ui.Ctrl, k, func() { l.screenKey(ui.Ctrl, k) })
	}

	ui.Column().Style(pageStyle).Children(func() {
		ui.Row().Style(searchRowStyle).Children(func() {
			ui.Icon(searchIcon).Style(searchIconStyle)
			ui.Show(func() bool { return l.topScreen() != nil }, func() {
				ui.Text(func() string { return l.topScreen().title }).Style(breadcrumbStyle)
			})
			l.inputEl = ui.TextInput(l.query)
			l.input = l.inputEl.
				MaxLength(255).
				Password(func() bool {
					sc := l.topScreen()
					return sc != nil && sc.password
				}).
				Placeholder(func() string {
					if sc := l.topScreen(); sc != nil && sc.placeholder != "" {
						return sc.placeholder
					}
					return "Search for apps and commands..."
				}).
				OnSubmit(l.open).
				OnChange(func() {
					// A new query starts at its best result and at the top.
					l.dropWantedIcons()
					l.chosen.Set(firstSelectable(l.results.Peek()))
					if l.list != nil {
						l.list.ScrollTo(0, s.Start)
					}
				}).
				OnTextKey(func(k ui.TextKey) bool {
					if sc := l.topScreen(); sc != nil && sc.textKey != nil {
						return sc.textKey(k)
					}
					return false
				}).
				Label("Search apps").
				Style(inputStyle).
				OnKey(func(k ui.KeyEvent) bool { return l.paletteKey(k) })
			ui.Show(func() bool { return l.topScreen() == nil && aiEnabled() }, func() {
				ui.Text("Quick AI").Style(hintStyle)
				ui.Box().Style(keycapStyle).Children(func() {
					ui.Text("Tab").Style(keycapTextStyle)
				})
			})
			if l.shortcut != "" {
				ui.Text(keys(l.shortcut)).Style(hintStyle)
			}
		})
		ui.Divider()
		ui.Box().Style(resultsStyle).Children(func() {
			ui.Show(func() bool {
				sc := l.topScreen()
				return sc != nil && sc.body != nil
			}, func() {
				ui.Dynamic(func() {
					l.list = nil
					if sc := l.topScreen(); sc != nil && sc.body != nil {
						sc.body()
					}
				})
			}, func() {
				l.list = ui.List(l.results, func(r result) string { return r.key }, l.row).
					Select(l.chosen).
					SelectionColor(s.Transparent).
					EstimatedRowHeight(38).
					RowLabel(func(r result) string { return r.title }).
					RowStyle(listRowStyle).
					OnActivate(func(result) { l.open() }).
					Style(listStyle)
				ui.Show(func() bool { return len(l.results.Get()) == 0 }, func() {
					ui.Column().Style(emptyStateStyle).Children(func() {
						ui.Icon(searchIcon).Style(emptyIconStyle)
						ui.Text(func() string {
							if l.loading.Get() {
								return "Finding apps…"
							}
							if strings.TrimSpace(l.query.Get()) != "" {
								return "No results"
							}
							return "Nothing here yet"
						}).Style(emptyTitleStyle)
						ui.Text(func() string {
							if l.loading.Get() {
								return "Looking for installed apps"
							}
							if strings.TrimSpace(l.query.Get()) != "" {
								return "Try a different search"
							}
							return "Type to search apps and commands"
						}).Style(emptyHintStyle)
					})
				})
			})
		})
		ui.Divider()
		var actionsAnchor ui.Element
		ui.Row().Style(footerStyle).Children(func() {
			ui.Text(l.footerHint()).Style(hintStyle, s.Grow(1))
			ui.Show(func() bool {
				res, _ := l.selected()
				return res.key != ""
			}, func() {
				ui.Text(func() string { return l.actionLabel() }).Style(actionStyle)
				keycapView("↵")
				ui.Box().Style(vDividerStyle)
			})
			actionsAnchor = ui.Row().Style(footerActionsStyle, s.Dynamic(func() s.Attr {
				if l.actionOpen.Get() {
					return s.Background(s.RGBA(255, 255, 255, 0.10))
				}
				return s.Attr{}
			})).OnClick(l.toggleActionMenu)
			actionsAnchor.Children(func() {
				ui.Text("Actions").Style(hintStyle)
				keycapView("Ctrl")
				keycapView("K")
			})
		})
		ui.PopoverBase(actionsAnchor, l.actionOpen, l.actionMenuView, ui.Placement{Side: ui.SideTop, Align: s.End, Offset: 8})
	})
}

func (l *launcher) row(res result, lr ui.ListRow) {
	ui.Column().Style(listRowStyle).Children(func() {
		if res.section != "" {
			ui.Text(res.section).Style(sectionStyle)
		}
		if res.kind == kindCalc && res.calcVal != "" {
			ui.Box().Style(calcWrapStyle).Children(func() {
				ui.Row().Style(s.Dynamic(func() s.Attr {
					if lr.Selected() {
						return calcCardSelStyle
					}
					return calcCardStyle
				})).Children(func() {
					ui.Column().Style(calcHalfStyle).Children(func() {
						ui.Text(res.calcExpr).Style(calcBigStyle)
						leftChip := res.calcChip
						if leftChip == "" {
							leftChip = "Expression"
						}
						ui.Box().Style(calcChipStyle).Children(func() {
							ui.Text(leftChip).Style(calcChipTextStyle)
						})
					})
					ui.Box().Style(calcVDividerStyle)
					ui.Column().Style(calcHalfStyle).Children(func() {
						answer := res.calcDisplay
						if answer == "" {
							answer = res.calcVal
						}
						ui.Text(answer).Style(calcBigStyle)
						rightChip := res.calcUnit
						if rightChip == "" {
							rightChip = "Answer"
						}
						ui.Box().Style(calcChipStyle).Children(func() {
							ui.Text(rightChip).Style(calcChipTextStyle)
						})
						if res.calcNote != "" {
							ui.Text(res.calcNote).Style(calcNoteStyle)
						}
					})
				})
			})
			return
		}
		ui.Row().Style(s.Dynamic(func() s.Attr {
			if lr.Selected() {
				return rowSelectedStyle
			}
			return rowStyle
		})).Children(func() {
			switch res.kind {
			case kindApp:
				// The icon is drawn in the background; the avatar shows first
				// and the image swaps in when the tick changes.
				ui.Dynamic(func() {
					_ = l.iconTick.Get()
					if bitmap := l.iconOf(res.app); bitmap != nil {
						ui.Image(bitmap).Style(rowIconStyle)
					} else {
						ui.Avatar(res.title, nil).Style(rowIconStyle)
					}
				})
			case kindCalc:
				ui.Icon(calcIcon).Style(rowSVGStyle, s.TextColor(s.Palette.Accent))
			case kindItem:
				if res.image != nil {
					ui.Image(res.image).Style(rowIconStyle)
				} else if res.icon != nil {
					ui.Icon(res.icon).Style(rowSVGStyle)
				} else {
					ui.Avatar(res.title, nil).Style(rowIconStyle)
				}
			case kindCommand:
				if cmd := l.commandByID(res.key); cmd != nil && cmd.icon != nil {
					ui.Icon(cmd.icon).Style(rowSVGStyle)
				} else {
					ui.Avatar(res.title, nil).Style(rowIconStyle)
				}
			}
			if hk := l.rowHotkey(res); hk != "" {
				ui.Text(res.title).Style(rowTitle, s.Grow(0))
				ui.Row().Style(rowKeysStyle).Children(func() {
					for _, key := range paletteSplitKeys(hk) {
						keycapView(key)
					}
				})
				ui.Box().Style(s.Grow(1))
			} else {
				ui.Text(res.title).Style(rowTitle)
			}
			ui.Text(res.right).Style(rowRight)
		})
	})
}

// keycapView draws one small key cap in the current element.
func keycapView(text string) {
	ui.Box().Style(keycapStyle).Children(func() {
		ui.Text(text).Style(keycapTextStyle)
	})
}

// actionLabel is the footer verb for the chosen row.
func (l *launcher) actionLabel() string {
	if l.results == nil {
		return "Open"
	}
	res, _ := l.selected()
	switch res.kind {
	case kindApp:
		return "Open Application"
	case kindCommand:
		return "Run Command"
	case kindCalc:
		return "Copy Answer"
	case kindItem:
		if res.action != "" {
			return res.action
		}
	}
	return "Open"
}

func (l *launcher) footerHint() string {
	if l.shortcut != "" {
		return keys(l.shortcut) + " to show or hide"
	}
	return "NanoCast · MyGo"
}

// keys spells a shortcut as the platform does: ⌥Space on macOS.
func keys(shortcut string) string {
	if runtime.GOOS != "darwin" {
		return shortcut
	}
	return strings.NewReplacer("CmdOrCtrl+", "⌘", "Cmd+", "⌘", "Ctrl+", "⌃", "Alt+", "⌥", "Shift+", "⇧").Replace(shortcut)
}

// resetQuery empties the search field and scrolls to the first row.
func (l *launcher) resetQuery() {
	l.closeActionMenu()
	l.query.Set("")
	l.dropWantedIcons()
	if l.results != nil {
		l.chosen.Set(firstSelectable(l.results.Peek()))
	}
	if l.list != nil {
		l.list.ScrollTo(0, s.Start)
	}
}

// paletteKey is the search field's key handler: the top screen sees keys
// first, then app shortcuts run on the root view.
func (l *launcher) paletteKey(k ui.KeyEvent) bool {
	if l.screenKey(k.Mods, k.Key) {
		return true
	}
	if l.topScreen() != nil {
		return false
	}
	if l.actionOpen != nil && l.actionOpen.Peek() {
		return false
	}
	if runtime.GOOS == "windows" && k.Mods == ui.Ctrl|ui.Shift && k.Key == ui.KeyEnter {
		res, idx := l.selected()
		if idx >= 0 && res.kind == kindApp {
			l.runAction(l.adminAction(res))
			return true
		}
	}
	return l.tryUninstallKey(k)
}

func paletteKeyVK(k ui.Key) uint32 {
	switch {
	case k >= ui.KeyA && k <= ui.KeyZ:
		return uint32('A' + (k - ui.KeyA))
	case k >= ui.Key0 && k <= ui.Key9:
		return uint32('0' + (k - ui.Key0))
	case k >= ui.KeyF1 && k <= ui.KeyF12:
		return vkF1 + uint32(k-ui.KeyF1)
	}
	switch k {
	case ui.KeySpace:
		return vkSpace
	case ui.KeyTab:
		return vkTab
	case ui.KeyEnter:
		return vkReturn
	case ui.KeyEscape:
		return vkEscape
	case ui.KeyBackspace:
		return vkBack
	case ui.KeyInsert:
		return vkInsert
	case ui.KeyDelete:
		return vkDelete
	case ui.KeyHome:
		return vkHome
	case ui.KeyEnd:
		return vkEnd
	case ui.KeyPageUp:
		return vkPrior
	case ui.KeyPageDown:
		return vkNext
	case ui.KeyUp:
		return vkUp
	case ui.KeyDown:
		return vkDown
	case ui.KeyLeft:
		return vkLeft
	case ui.KeyRight:
		return vkRight
	case ui.KeyMinus:
		return 0xBD
	case ui.KeyEqual:
		return vkOEMPlus
	case ui.KeyComma:
		return 0xBC
	case ui.KeyPeriod:
		return 0xBE
	case ui.KeySlash:
		return 0xBF
	case ui.KeySemicolon:
		return 0xBA
	case ui.KeyQuote:
		return 0xDE
	case ui.KeyBracketLeft:
		return 0xDB
	case ui.KeyBracketRight:
		return 0xDD
	case ui.KeyBackslash:
		return 0xDC
	case ui.KeyBackquote:
		return 0xC0
	}
	return 0
}

func paletteHotkeyMods(mods ui.Modifiers) uint32 {
	var out uint32
	if mods&ui.Ctrl != 0 {
		out |= modControl
	}
	if mods&ui.Alt != 0 {
		out |= modAlt
	}
	if mods&ui.Shift != 0 {
		out |= modShift
	}
	if mods&ui.Super != 0 {
		out |= modWin
	}
	return out
}

// tryUninstallKey mirrors C++ uninstallSelectedApp: the configured key on an
// app row asks, then runs the uninstaller. A bare key still edits the query
// unless the caret is at the end.
func (l *launcher) tryUninstallKey(k ui.KeyEvent) bool {
	st := l.settings
	if st == nil || !st.uninstallKeyOn {
		return false
	}
	mods := paletteHotkeyMods(k.Mods)
	if mods != st.uninstallKey.Mods {
		return false
	}
	vk := paletteKeyVK(k.Key)
	if vk == 0 || vk != st.uninstallKey.VK {
		return false
	}
	res, _ := l.selected()
	if res.kind != kindApp {
		return false
	}
	if mods == 0 {
		start, end := 0, 0
		if l.inputEl != nil {
			start, end = l.inputEl.TextSelection()
		}
		length := len([]rune(l.query.Peek()))
		if start != end || end != length {
			return false
		}
	}
	app := res.app
	l.hide()
	if l.uninstall != nil {
		if err := l.uninstall(app); err != nil {
			log.Printf("uninstalling %s: %v", app.Name, err)
		}
	}
	return true
}
