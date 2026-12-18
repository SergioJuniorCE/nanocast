package main

import (
	"slices"
	"strings"
	"time"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

const (
	suiTabAliases    = "aliases"
	suiTabQuicklinks = "quicklinks"
)

const (
	suiStatusNormal = iota
	suiStatusError
	suiStatusWarning
)

type suiEditorStatus struct {
	Text string
	Kind int
}

type suiListEditor struct {
	l     *launcher
	store settingsUIStore
	win   *mygo.Window
	close func()

	tabIndex   *ui.Signal[int]
	aliases    *ui.Signal[[]suiEntry]
	quicklinks *ui.Signal[[]suiEntry]
	selected   *ui.Signal[string]
	draft      *ui.Signal[bool]
	name       *ui.Signal[string]
	target     *ui.Signal[string]
	status     *ui.Signal[suiEditorStatus]

	nameInput   *ui.TextInputElement
	targetInput *ui.TextInputElement
	editIndex   int
}

func equalSUIEntries(a, b []suiEntry) bool { return slices.Equal(a, b) }

var listEditorOpen *suiListEditor

func suiTabIndex(tab string) int {
	if tab == suiTabQuicklinks {
		return 1
	}
	return 0
}

func newSUIListEditor(l *launcher, store settingsUIStore, tab string) *suiListEditor {
	reloadErr := store.Reload()
	e := &suiListEditor{
		l:          l,
		store:      store,
		tabIndex:   ui.NewSignal(suiTabIndex(tab)),
		aliases:    ui.NewSignalFunc(store.Entries("Aliases"), equalSUIEntries),
		quicklinks: ui.NewSignalFunc(store.Entries("Quicklinks"), equalSUIEntries),
		selected:   ui.NewSignal(""),
		draft:      ui.NewSignal(false),
		name:       ui.NewSignal(""),
		target:     ui.NewSignal(""),
		status:     ui.NewSignal(suiEditorStatus{}),
		editIndex:  -1,
		close:      func() {},
	}
	if reloadErr != nil {
		e.status.Set(suiEditorStatus{Text: "Could not read settings.ini.", Kind: suiStatusError})
	}
	return e
}

func openListEditorUI(l *launcher, tab string) {
	if listEditorOpen != nil {
		e := listEditorOpen
		if win := e.win; win != nil {
			if e.tabIndex.Peek() != suiTabIndex(tab) {
				e.switchTab(tab)
			}
			win.Show()
			win.Focus()
		}
		return
	}
	e := newSUIListEditor(l, settingsUINewStore(l), tab)
	win := mygo.NewWindow(mygo.WindowOptions{
		Title:           "NanoCast Aliases and Quicklinks",
		Width:           720,
		Height:          520,
		MinWidth:        540,
		MinHeight:       380,
		BackgroundColor: "#1f1f1f",
		Content:         ui.View(e.view),
	})
	e.win = win
	e.close = func() { win.Close() }
	listEditorOpen = e
	win.OnClosed(func() {
		if listEditorOpen == e {
			listEditorOpen = nil
		}
		e.win = nil
		e.close = func() {}
	})
}

func (e *suiListEditor) isQuicklinks() bool { return e.tabIndex.Peek() == 1 }

func (e *suiListEditor) section() string {
	if e.isQuicklinks() {
		return "Quicklinks"
	}
	return "Aliases"
}

func (e *suiListEditor) entries() []suiEntry {
	if e.isQuicklinks() {
		return e.quicklinks.Peek()
	}
	return e.aliases.Peek()
}

func (e *suiListEditor) setEntries(next []suiEntry) {
	if e.isQuicklinks() {
		e.quicklinks.Set(next)
	} else {
		e.aliases.Set(next)
	}
}

func (e *suiListEditor) selectedIndex() int {
	name := e.selected.Peek()
	if name == "" {
		return -1
	}
	for i, entry := range e.entries() {
		if entry.Key == name {
			return i
		}
	}
	return -1
}

func (e *suiListEditor) setStatus(text string, kind int) {
	e.status.Set(suiEditorStatus{Text: text, Kind: kind})
}

func (e *suiListEditor) applyTabChange() {
	e.cancelDraft()
	e.selected.Set("")
}

func (e *suiListEditor) switchTab(tab string) {
	idx := suiTabIndex(tab)
	if e.tabIndex.Peek() == idx {
		return
	}
	e.tabIndex.Set(idx)
	e.applyTabChange()
}

func (e *suiListEditor) validationWarning(target string, saved bool) string {
	if e.isQuicklinks() {
		if !suiLooksLikeQuicklinkTarget(target) {
			if saved {
				return "Warning: this doesn't look like a URL, path, or placeholder."
			}
			return "Warning: this doesn't look like a URL, path, or placeholder. You can still save."
		}
		return ""
	}
	known := settingsUIAliasKnownTargetsHook(e.l)
	if len(known) > 0 && !suiTargetKnown(target, known) {
		if saved {
			return "Warning: no installed app or command matches this target."
		}
		return "Warning: no installed app or command matches this target. You can still save."
	}
	return ""
}

func (e *suiListEditor) updateValidation() {
	if !e.draft.Peek() {
		return
	}
	entries := e.entries()
	name := e.name.Peek()
	target := e.target.Peek()
	exclude := -1
	if e.editIndex >= 0 {
		exclude = e.editIndex
	}
	err := validateSUIListName(name, entries, exclude)
	if err == "" {
		err = validateSUIListTarget(target, e.isQuicklinks())
	}
	if err != "" {
		e.setStatus(err, suiStatusError)
		return
	}
	if warn := e.validationWarning(target, false); warn != "" {
		e.setStatus(warn, suiStatusWarning)
		return
	}
	e.setStatus("", suiStatusNormal)
}

func (e *suiListEditor) startDraft(index int) {
	entries := e.entries()
	e.draft.Set(true)
	e.editIndex = index
	name, target := "", ""
	if index >= 0 && index < len(entries) {
		name = entries[index].Key
		target = entries[index].Value
	}
	e.name.Set(name)
	e.target.Set(target)
	e.updateValidation()
	if e.nameInput != nil {
		e.nameInput.Focus()
	}
}

func (e *suiListEditor) cancelDraft() {
	e.draft.Set(false)
	e.editIndex = -1
	e.name.Set("")
	e.target.Set("")
	e.setStatus("", suiStatusNormal)
}

func (e *suiListEditor) saveDraft() bool {
	if !e.draft.Peek() {
		return false
	}
	entries := e.entries()
	name := strings.TrimSpace(e.name.Peek())
	target := strings.TrimSpace(e.target.Peek())
	exclude := -1
	if e.editIndex >= 0 {
		exclude = e.editIndex
	}
	err := validateSUIListName(name, entries, exclude)
	if err == "" {
		err = validateSUIListTarget(target, e.isQuicklinks())
	}
	if err != "" {
		e.setStatus(err, suiStatusError)
		if e.nameInput != nil && (strings.HasPrefix(err, "Enter a name") || strings.HasPrefix(err, "Names cannot")) {
			e.nameInput.Focus()
		} else if e.targetInput != nil {
			e.targetInput.Focus()
		}
		return false
	}
	warn := e.validationWarning(target, true)
	next := append([]suiEntry(nil), entries...)
	savedIndex := e.editIndex
	if savedIndex >= 0 && savedIndex < len(next) {
		next[savedIndex] = suiEntry{Key: name, Value: target}
	} else {
		next = append(next, suiEntry{Key: name, Value: target})
		savedIndex = len(next) - 1
	}
	if err := e.store.ReplaceSection(e.section(), next); err != nil {
		e.setStatus("Could not save settings.ini. Check that the file is writable.", suiStatusError)
		return false
	}
	e.setEntries(next)
	settingsUISettingsChangedHook()
	e.draft.Set(false)
	e.editIndex = -1
	e.name.Set("")
	e.target.Set("")
	e.selected.Set(name)
	if savedIndex >= 0 {
		e.selected.Set(next[savedIndex].Key)
	}
	if warn == "" {
		e.setStatus("Saved.", suiStatusNormal)
	} else {
		e.setStatus(warn, suiStatusWarning)
	}
	return true
}

func (e *suiListEditor) removeSelected() {
	idx := e.selectedIndex()
	if idx < 0 {
		e.setStatus("Select a row to remove.", suiStatusNormal)
		return
	}
	entries := e.entries()
	next := append([]suiEntry(nil), entries[:idx]...)
	next = append(next, entries[idx+1:]...)
	if err := e.store.ReplaceSection(e.section(), next); err != nil {
		e.setStatus("Could not save settings.ini. Check that the file is writable.", suiStatusError)
		return
	}
	e.setEntries(next)
	if e.draft.Peek() {
		e.cancelDraft()
	}
	if len(next) > 0 {
		e.selected.Set(next[min(idx, len(next)-1)].Key)
	} else {
		e.selected.Set("")
	}
	settingsUISettingsChangedHook()
	e.setStatus("Removed.", suiStatusNormal)
}

func (e *suiListEditor) editSelected() {
	idx := e.selectedIndex()
	if idx < 0 {
		e.setStatus("Select a row to edit.", suiStatusNormal)
		return
	}
	e.startDraft(idx)
}

func (e *suiListEditor) openSelected() {
	target := ""
	if e.draft.Peek() && e.isQuicklinks() {
		target = strings.TrimSpace(e.target.Peek())
	} else {
		if idx := e.selectedIndex(); idx >= 0 {
			target = e.entries()[idx].Value
		}
	}
	if target == "" {
		e.setStatus("Select a quicklink to open.", suiStatusError)
		return
	}
	expanded := expandSUIQuicklink(target, time.Now(), settingsUIClipboardTextHook())
	if expanded == "" {
		e.setStatus("Nothing to open.", suiStatusError)
		return
	}
	if err := settingsUIOpenQuicklinkHook(expanded); err != nil {
		e.setStatus("Could not open the target.", suiStatusError)
	}
}

func (e *suiListEditor) closeWindow() {
	if e.close != nil {
		e.close()
	}
}

var (
	suiEditorRootStyle = s.Of(
		s.Width(s.Fill), s.Height(s.Fill), s.Padding(20), s.Gap(10),
		s.Background(s.Hex("#1f1f1f")),
	)

	suiEditorTableStyle = s.Of(
		s.Grow(1), s.MinHeight(120),
		s.Background(s.Hex("#262628")), s.Radius(8),
		s.BorderWidth(1), s.BorderColor(s.Palette.Border),
		s.Overflow(s.Clip),
	)

	suiEditorHeaderStyle = s.Of(
		s.Direction(s.Horizontal), s.Align(s.Center), s.Gap(12),
		s.Padding(8, 10), s.Background(s.Hex("#2e2e31")),
	)

	suiEditorRowStyle = s.Of(
		s.Direction(s.Horizontal), s.Align(s.Center), s.Gap(12),
		s.Padding(0, 10), s.Height(30), s.Width(s.Fill),
		s.Hover(s.Background(s.RGBA(255, 255, 255, 0.05))),
	)

	suiEditorRowSelectedStyle = s.Of(
		suiEditorRowStyle, s.Background(s.RGBA(255, 255, 255, 0.10)),
	)

	suiEditorFieldLabelStyle = s.Of(s.Width(96), s.NoShrink(true), s.TextColor(s.Palette.TextMuted))

	suiEditorHintStyle = s.Of(s.FontSize(12), s.TextColor(s.Palette.TextMuted))
)

func (e *suiListEditor) tableRow(item suiEntry) {
	ui.Row().Style(s.Dynamic(func() s.Attr {
		if e.selected.Get() == item.Key {
			return suiEditorRowSelectedStyle
		}
		return suiEditorRowStyle
	})).OnClick(func() {
		e.selected.Set(item.Key)
	}).Children(func() {
		ui.Text(item.Key).Style(s.Width(160), s.SingleLine(true))
		ui.Text(item.Value).Style(s.Grow(1), s.SingleLine(true), s.TextColor(s.Palette.TextMuted))
	})
}

func (e *suiListEditor) formRow(label func() string, input **ui.TextInputElement, sig *ui.Signal[string], inputLabel func() string, placeholder string) {
	ui.Row().Style(s.Direction(s.Horizontal), s.Align(s.Center), s.Gap(8), s.Width(s.Fill), s.Reverse(true)).Children(func() {
		t := ui.TextInput(sig)
		t.Placeholder(placeholder)
		t.OnChange(e.updateValidation)
		t.OnSubmit(func() { e.saveDraft() })
		t.Label(inputLabel)
		t.Style(s.Grow(1), s.Height(32))
		*input = t
		ui.Text(label).Style(suiEditorFieldLabelStyle)
	})
}

func (e *suiListEditor) view() {
	c := ui.Current()
	applySUITheme(c)
	ui.Shortcut(0, ui.KeyEscape, e.closeWindow)

	ui.Column().Style(suiEditorRootStyle).Children(func() {
		ui.Segmented(e.tabIndex, "Aliases", "Quicklinks").
			OnChange(e.applyTabChange).
			Style(s.Width(240))

		ui.Column().Style(suiEditorTableStyle).Children(func() {
			ui.Row().Style(suiEditorHeaderStyle).Children(func() {
				ui.Text(func() string {
					if e.tabIndex.Get() == 0 {
						return "Alias"
					}
					return "Name"
				}).Style(s.Width(160))
				ui.Text(func() string {
					if e.tabIndex.Get() == 0 {
						return "Target"
					}
					return "URL or path"
				}).Style(s.Grow(1))
			})
			ui.Divider()
			ui.ScrollView().Style(s.Grow(1), s.Height(0)).Children(func() {
				ui.For(func() []suiEntry {
					if e.tabIndex.Get() == 0 {
						return e.aliases.Get()
					}
					return e.quicklinks.Get()
				}, func(x suiEntry) string { return strings.ToLower(x.Key) }, e.tableRow)
			})
		})

		ui.Row().Style(s.Direction(s.Horizontal), s.Align(s.Center), s.Gap(8)).Children(func() {
			ui.Button("Add").OnClick(func() { e.startDraft(-1) })
			ui.Button("Edit").OnClick(e.editSelected)
			ui.Button("Remove").OnClick(e.removeSelected)
			ui.Show(func() bool { return e.tabIndex.Get() == 1 }, func() {
				ui.Button("Test/Open").OnClick(e.openSelected)
			})
		})

		ui.Column().Style(s.Gap(10), s.Width(s.Fill)).Children(func() {
			e.formRow(
				func() string {
					if e.tabIndex.Get() == 0 {
						return "Alias:"
					}
					return "Name:"
				},
				&e.nameInput, e.name,
				func() string {
					if e.tabIndex.Get() == 0 {
						return "Alias name"
					}
					return "Quicklink name"
				},
				"",
			)
			e.formRow(
				func() string {
					if e.tabIndex.Get() == 0 {
						return "Target:"
					}
					return "URL or path:"
				},
				&e.targetInput, e.target,
				func() string {
					if e.tabIndex.Get() == 0 {
						return "Alias target"
					}
					return "Quicklink target"
				},
				"",
			)
			ui.Text(func() string {
				if e.tabIndex.Get() == 0 {
					return "Target: app name, app ID, or command ID (for example nanocast:clipboard)."
				}
				return "{query}: typed text, {clipboard}: clipboard, {date}: today's date."
			}).Style(suiEditorHintStyle)
			ui.Text(func() string { return e.status.Get().Text }).Style(s.Dynamic(func() s.Attr {
				switch e.status.Get().Kind {
				case suiStatusError:
					return s.TextColor(s.Palette.Danger)
				case suiStatusWarning:
					return s.TextColor(s.Palette.Warning)
				}
				return s.TextColor(s.Palette.TextMuted)
			}))
		})

		ui.Row().Style(s.Direction(s.Horizontal), s.Justify(s.End), s.Gap(8)).Children(func() {
			ui.Button("Cancel").Disabled(func() bool { return !e.draft.Get() }).OnClick(e.cancelDraft)
			ui.PrimaryButton("Save").Disabled(func() bool { return !e.draft.Get() }).OnClick(func() { e.saveDraft() })
		})
	})
}
