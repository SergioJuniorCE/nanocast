// Notes UI and palette feature: a floating MyGo window editing one note at
// a time as rich text (package ui/richtext), saved as Markdown in the same
// %APPDATA%\NanoCast\notes\*.md files and naming as the C++ version, with
// the formatting bar, find bar, rename bar, and Search Notes/New Note/Open
// Notes commands.
package main

import (
	"fmt"
	"log"
	"os"
	"path/filepath"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/egoist/mygo"
	st "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
	"github.com/egoist/mygo/ui/richtext"
)

func init() {
	registerFeature(feature{name: "notes", commands: notesCommands})
}

var (
	noteIcon    = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z"/><path d="M14 2v4a2 2 0 0 0 2 2h4"/><path d="M10 9H8"/><path d="M16 13H8"/><path d="M16 17H8"/></svg>`))
	newNoteIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z"/><path d="M14 2v4a2 2 0 0 0 2 2h4"/><path d="M9 15h6"/><path d="M12 18v-6"/></svg>`))
)

// activeNotes is the open notes window's session, nil while it is closed.
var activeNotes *noteSession

func notesDir(l *launcher) string      { return filepath.Join(l.configDir, "notes") }
func notesLastPath(l *launcher) string { return filepath.Join(l.configDir, "notes-last.txt") }

func notesCommands(l *launcher) []command {
	return []command{
		{
			id: "nanocast:notes", title: "Open Notes", keywords: "notes memo",
			icon: noteIcon,
			run:  func() error { openNotesLast(l); return nil },
		},
		{
			id: "nanocast:new-note", title: "New Note", keywords: "notes create",
			icon: newNoteIcon,
			run:  func() error { openNewNote(l); return nil },
		},
		{
			id: "nanocast:search-notes", title: "Search Notes", keywords: "notes find",
			icon: noteIcon, keepOpen: true,
			run: func() error {
				l.push(notesSearchScreen(l))
				return nil
			},
		},
	}
}

// notesSearchScreen lists and searches the notes folder from the palette;
// its cache lives only while the screen is pushed.
var notesConfirmDelete = func(title string) bool {
	res, err := mygo.Dialog.Message(mygo.MessageOptions{
		Type:          mygo.MessageWarning,
		Title:         "NanoCast",
		Message:       "Move \"" + title + "\" to the Recycle Bin?",
		Buttons:       []string{"OK", "Cancel"},
		DefaultButton: 0,
		CancelButton:  1,
	})
	return err == nil && res.Button == 0
}

func notesSearchScreen(l *launcher) *screen {
	dir := notesDir(l)
	var cache noteSearchCache
	tick := ui.NewSignal(0)
	return &screen{
		title:       "Notes",
		placeholder: "Search notes…",
		tick:        tick,
		items: func(q string) []result {
			summaries := noteSearchCached(dir, &cache, q)
			out := make([]result, 0, len(summaries))
			for _, summary := range summaries {
				id := summary.id
				title := summary.displayTitle()
				res := result{
					key:    "note:" + id,
					kind:   kindItem,
					title:  title,
					right:  "Note",
					action: "Open Note",
					icon:   noteIcon,
					run: func() error {
						openNoteByID(l, id)
						return nil
					},
					actions: []action{
						{id: "open", label: "Open", icon: actionOpenIcon, keys: "↵", group: 0, run: func() error {
							l.hide()
							openNoteByID(l, id)
							return nil
						}},
						{id: "copy-contents", label: "Copy contents", icon: actionCopyIcon, group: 1, run: func() error {
							l.hide()
							if text, ok := noteRead(dir, id); ok && l.copyText != nil {
								l.copyText(text)
							}
							return nil
						}},
						{id: "delete-note", label: "Delete note", icon: actionTrashIcon, group: 3, run: func() error {
							if !notesConfirmDelete(title) {
								return nil
							}
							if noteTrash(dir, id) {
								cache.clear()
								tick.Update(func(v int) int { return v + 1 })
							}
							return nil
						}},
					},
				}
				if len(out) == 0 {
					res.section = "Notes"
				}
				out = append(out, res)
			}
			return out
		},
		onClose: func() { cache.clear() },
	}
}

// noteSession is the notes window's state, created when the window opens and
// released when it closes.
type noteSession struct {
	dir, lastPath string
	id            string
	doc           *richtext.Document
	dirty         bool
	saveCancel    func()
	ctx           *ui.Context
	win           *mygo.Window
	closeOK       bool

	onNewNote    func()
	onSearch     func()
	onOpenFolder func() error

	findOpen   *ui.Signal[bool]
	findQuery  *ui.Signal[string]
	findLabel  *ui.Signal[string]
	renameOpen *ui.Signal[bool]
	renameText *ui.Signal[string]
	renameErr  *ui.Signal[string]
	linkOpen   *ui.Signal[bool]
	linkURL    *ui.Signal[string]
	saveFailed *ui.Signal[bool]

	findMatches []noteRange
	findIndex   int
	findInput   *ui.TextInputElement
	findInputEl ui.Element
	renameInput *ui.TextInputElement
	renameEl    ui.Element
	editor      ui.Element
	linkButton  ui.Element
}

func newNoteSession(dir, lastPath string) *noteSession {
	return &noteSession{
		dir: dir, lastPath: lastPath,
		findOpen:   ui.NewSignal(false),
		findQuery:  ui.NewSignal(""),
		findLabel:  ui.NewSignal(""),
		renameOpen: ui.NewSignal(false),
		renameText: ui.NewSignal(""),
		renameErr:  ui.NewSignal(""),
		linkOpen:   ui.NewSignal(false),
		linkURL:    ui.NewSignal(""),
		saveFailed: ui.NewSignal(false),
	}
}

func noteTitleOfID(id string) string {
	if len(id) > 3 {
		return id[:len(id)-3]
	}
	return id
}

func noteNormalizeNewlines(s string) string {
	if !strings.ContainsRune(s, '\r') {
		return s
	}
	var b strings.Builder
	b.Grow(len(s))
	for i := 0; i < len(s); i++ {
		if s[i] == '\r' {
			b.WriteByte('\n')
			if i+1 < len(s) && s[i+1] == '\n' {
				i++
			}
		} else {
			b.WriteByte(s[i])
		}
	}
	return b.String()
}

func noteOpenableURL(url string) string {
	lower := strings.ToLower(url)
	if strings.HasPrefix(lower, "http://") || strings.HasPrefix(lower, "https://") || strings.HasPrefix(lower, "mailto:") {
		return url
	}
	return ""
}

func (s *noteSession) source() string {
	if s.doc == nil {
		return ""
	}
	return s.doc.Text().Markdown()
}

func (s *noteSession) plainText() string {
	if s.doc == nil {
		return ""
	}
	return s.doc.Text().PlainText()
}

func (s *noteSession) title() string {
	title := noteTitleOfID(s.id)
	if !noteIsUnnamed(title) {
		return title
	}
	if first, ok := noteFirstLine(s.source()); ok {
		return first
	}
	return noteDisplayName(title)
}

func (s *noteSession) updateTitle() {
	if s.win != nil {
		s.win.SetTitle(s.title())
	}
}

func (s *noteSession) saveLastID(id string) {
	if s.lastPath == "" {
		return
	}
	if err := os.MkdirAll(filepath.Dir(s.lastPath), 0o755); err != nil {
		return
	}
	if err := os.WriteFile(s.lastPath, []byte(id), 0o644); err != nil {
		log.Printf("notes: last id: %v", err)
	}
}

func readNoteLastID(path string) string {
	bytes, ok := noteReadBytes(path, 1024)
	if !ok {
		return ""
	}
	id := string(bytes)
	if !utf8.ValidString(id) || !noteValidNoteID(id) {
		return ""
	}
	return id
}

func (s *noteSession) loadID(id string) bool {
	text, ok := noteRead(s.dir, id)
	if !ok {
		return false
	}
	s.id = id
	s.doc = richtext.NewDocument(richtext.ParseMarkdown(noteNormalizeNewlines(text)))
	s.doc.SetSelection(0, 0)
	s.dirty = false
	if s.saveCancel != nil {
		s.saveCancel()
		s.saveCancel = nil
	}
	s.findOpen.Set(false)
	s.renameOpen.Set(false)
	s.renameErr.Set("")
	s.linkOpen.Set(false)
	s.saveFailed.Set(false)
	s.findMatches = nil
	s.findIndex = -1
	s.findLabel.Set("")
	s.saveLastID(id)
	s.updateTitle()
	return true
}

// changed marks the note dirty and debounces its save, as the C++ 300 ms
// save timer did.
func (s *noteSession) changed() {
	s.dirty = true
	if s.saveCancel != nil {
		s.saveCancel()
		s.saveCancel = nil
	}
	if s.ctx != nil {
		s.saveCancel = s.ctx.After(300*time.Millisecond, func() {
			s.saveCancel = nil
			s.flush()
		})
	}
	s.updateTitle()
}

func (s *noteSession) runEdit(fn func()) {
	if s.doc == nil {
		return
	}
	before := s.doc.Version()
	fn()
	if s.doc.Version() != before {
		s.changed()
	}
}

// flush writes the current note, if edited, to its Markdown file.
func (s *noteSession) flush() bool {
	if s.doc == nil || s.id == "" {
		return true
	}
	if !s.dirty {
		return true
	}
	if !noteSave(s.dir, s.id, s.source()) {
		return false
	}
	s.dirty = false
	if s.saveCancel != nil {
		s.saveCancel()
		s.saveCancel = nil
	}
	return true
}

// ---- Formatting and links -------------------------------------------------

func (s *noteSession) openLink() {
	if s.doc == nil {
		return
	}
	url := s.doc.Formatting().Link
	if url == "" {
		anchor, caret := s.doc.Selection()
		if anchor > caret {
			anchor, caret = caret, anchor
		}
		if caret > anchor {
			selected := strings.TrimSpace(s.doc.Text().Slice(anchor, caret).String())
			if noteIsWebURL(selected) {
				url = selected
			}
		}
	}
	s.linkURL.Set(url)
	s.linkOpen.Set(true)
}

func (s *noteSession) setLink() {
	if s.doc == nil {
		return
	}
	url := strings.TrimSpace(s.linkURL.Peek())
	s.runEdit(func() { s.doc.SetLink(url) })
	s.linkOpen.Set(false)
}

func (s *noteSession) toggleHeading1() {
	if s.doc == nil {
		return
	}
	s.runEdit(func() {
		if s.doc.Formatting().Paragraph.Heading == 1 {
			s.doc.SetHeading(0)
		} else {
			s.doc.SetHeading(1)
		}
	})
}

func (s *noteSession) toolbar() {
	button := func(label string, width float32, run func()) ui.Element {
		return ui.Button(label).OnClick(run).Style(st.Padding(3, 8), st.MinWidth(width))
	}
	ui.Row().Style(
		st.Direction(st.Horizontal), st.Padding(16, 8, 16, 4), st.Gap(4), st.Align(st.Center),
	).Role(ui.RoleToolbar).Label("Format").KeepFocus().Children(func() {
		button("B", 28, func() { s.runEdit(s.doc.ToggleBold) })
		button("I", 28, func() { s.runEdit(s.doc.ToggleItalic) })
		button("H", 28, s.toggleHeading1)
		button("List", 46, func() { s.runEdit(func() { s.doc.ToggleList(richtext.Bullets) }) })
		button("Checklist", 74, func() { s.runEdit(func() { s.doc.ToggleList(richtext.Tasks) }) })
		button("Code", 50, func() { s.runEdit(s.doc.ToggleCode) })
		s.linkButton = button("Link", 44, s.openLink)
		ui.Popover(s.linkButton, s.linkOpen, func(panel ui.Element) {
			ui.Row().Style(st.Gap(6), st.Padding(8), st.Align(st.Center)).Children(func() {
				ui.TextInput(s.linkURL).OnSubmit(s.setLink).
					Placeholder("https://").Label("Link URL").Style(st.Width(240)).Focus()
				ui.PrimaryButton("Link").OnClick(s.setLink)
				ui.Show(func() bool { return s.doc.Formatting().Link != "" }, func() {
					ui.Button("Remove").OnClick(func() {
						s.runEdit(func() { s.doc.SetLink("") })
						s.linkOpen.Set(false)
					})
				})
			})
		})
	})
}

// ---- Find bar -------------------------------------------------------------

func (s *noteSession) updateFindLabel() {
	label := ""
	if s.findQuery.Peek() != "" {
		total := len(s.findMatches)
		if total > 0 && s.findIndex >= 0 && s.findIndex < total {
			label = fmt.Sprintf("%d/%d", s.findIndex+1, total)
		} else {
			label = fmt.Sprintf("0/%d", total)
		}
	}
	s.findLabel.Set(label)
}

func (s *noteSession) selectFindMatch() {
	if s.findIndex < 0 || s.findIndex >= len(s.findMatches) || s.doc == nil {
		return
	}
	r := s.findMatches[s.findIndex]
	s.doc.SetSelection(r.location, r.end())
	s.updateFindLabel()
}

func (s *noteSession) onFindChanged() {
	s.findMatches = noteFindMatches(s.plainText(), s.findQuery.Peek())
	if len(s.findMatches) == 0 {
		s.findIndex = -1
		s.updateFindLabel()
		return
	}
	anchor, caret := 0, 0
	if s.doc != nil {
		anchor, caret = s.doc.Selection()
	}
	pos := min(anchor, caret)
	s.findIndex = noteFindNextIndex(s.findMatches, pos, false)
	s.selectFindMatch()
}

func (s *noteSession) stepFind(backward bool) {
	s.findMatches = noteFindMatches(s.plainText(), s.findQuery.Peek())
	if len(s.findMatches) == 0 {
		s.findIndex = -1
		s.updateFindLabel()
		return
	}
	count := len(s.findMatches)
	if s.findIndex >= 0 && s.findIndex < count {
		if backward {
			s.findIndex = (s.findIndex + count - 1) % count
		} else {
			s.findIndex = (s.findIndex + 1) % count
		}
	} else {
		anchor, caret := 0, 0
		if s.doc != nil {
			anchor, caret = s.doc.Selection()
		}
		s.findIndex = noteFindNextIndex(s.findMatches, min(anchor, caret), backward)
	}
	s.selectFindMatch()
}

func (s *noteSession) focusFindInput() {
	ui.AfterFrame(func() {
		if !s.findOpen.Peek() || s.findInput == nil {
			return
		}
		s.findInput.Focus()
		s.findInput.SetTextSelection(0, utf8.RuneCountInString(s.findQuery.Peek()))
	})
}

func (s *noteSession) openFind() {
	if s.renameOpen.Peek() {
		s.cancelRename()
	}
	if !s.findOpen.Peek() {
		if s.doc != nil {
			anchor, caret := s.doc.Selection()
			if anchor > caret {
				anchor, caret = caret, anchor
			}
			runes := []rune(s.plainText())
			if caret > anchor && caret <= len(runes) {
				picked := string(runes[anchor:caret])
				if len([]rune(picked)) <= 100 && !strings.ContainsAny(picked, "\r\n") {
					s.findQuery.Set(picked)
				}
			}
		}
		s.findOpen.Set(true)
	}
	s.focusFindInput()
	s.onFindChanged()
}

func (s *noteSession) closeFind() {
	if !s.findOpen.Peek() {
		return
	}
	s.findOpen.Set(false)
	if s.editor.ID() != 0 {
		s.editor.Focus()
	}
}

func (s *noteSession) findBar() {
	ui.Row().Style(
		st.Direction(st.Horizontal), st.Padding(16, 0, 16, 4), st.Gap(4), st.Align(st.Center),
	).Role(ui.RoleToolbar).Label("Find").Children(func() {
		in := ui.TextInput(s.findQuery).
			OnChange(s.onFindChanged).
			OnTextKey(func(k ui.TextKey) bool {
				if k.Key == ui.KeyEnter || k.Key == ui.KeyF3 {
					s.stepFind(k.Mods&ui.Shift != 0)
					return true
				}
				if k.Key == ui.KeyEscape {
					s.closeFind()
					return true
				}
				return false
			}).
			Placeholder("Find")
		s.findInput = in
		in.Label("Find in note").Style(st.Grow(1)).AutoFocus().Ref(&s.findInputEl)
		ui.Text(func() string { return s.findLabel.Get() }).Style(st.MinWidth(46), st.TextColor(st.Palette.TextMuted)).Role(ui.RoleStatus)
		ui.Button("Prev").OnClick(func() { s.stepFind(true) })
		ui.Button("Next").OnClick(func() { s.stepFind(false) })
		ui.Button("x").OnClick(s.closeFind)
	})
}

// ---- Rename bar -----------------------------------------------------------

func (s *noteSession) focusRenameInput() {
	ui.AfterFrame(func() {
		if !s.renameOpen.Peek() || s.renameInput == nil {
			return
		}
		s.renameInput.Focus()
		s.renameInput.SetTextSelection(0, utf8.RuneCountInString(s.renameText.Peek()))
	})
}

func (s *noteSession) openRename() {
	if s.findOpen.Peek() {
		s.closeFind()
	}
	if !s.renameOpen.Peek() {
		s.renameText.Set(noteTitleOfID(s.id))
		s.renameErr.Set("")
		s.renameOpen.Set(true)
	}
	s.focusRenameInput()
}

func (s *noteSession) cancelRename() {
	if !s.renameOpen.Peek() {
		return
	}
	s.renameOpen.Set(false)
	s.renameErr.Set("")
	if s.editor.ID() != 0 {
		s.editor.Focus()
	}
}

func (s *noteSession) confirmRename() {
	if !s.renameOpen.Peek() {
		return
	}
	renamed, ok := noteRename(s.dir, s.id, s.renameText.Peek())
	if !ok {
		s.renameErr.Set("That title cannot be used, or the note could not be renamed.")
		return
	}
	if renamed != s.id {
		s.id = renamed
		s.saveLastID(s.id)
		s.updateTitle()
	}
	s.renameOpen.Set(false)
	s.renameErr.Set("")
	if s.editor.ID() != 0 {
		s.editor.Focus()
	}
}

func (s *noteSession) renameBar() {
	ui.Column().Style(st.Padding(16, 0, 16, 4), st.Gap(4)).Children(func() {
		ui.Row().Style(st.Direction(st.Horizontal), st.Gap(4), st.Align(st.Center)).Role(ui.RoleToolbar).Label("Rename").Children(func() {
			in := ui.TextInput(s.renameText).
				OnTextKey(func(k ui.TextKey) bool {
					if k.Key == ui.KeyEnter {
						s.confirmRename()
						return true
					}
					if k.Key == ui.KeyEscape {
						s.cancelRename()
						return true
					}
					return false
				})
			s.renameInput = in
			in.Label("Note title").Style(st.Grow(1)).AutoFocus().Ref(&s.renameEl)
			ui.Button("Rename").OnClick(s.confirmRename)
			ui.Button("Cancel").OnClick(s.cancelRename)
		})
		ui.Show(func() bool { return s.renameErr.Get() != "" }, func() {
			ui.Text(func() string { return s.renameErr.Get() }).
				Style(st.FontSize(12), st.TextColor(st.Palette.Danger)).Role(ui.RoleStatus)
		})
	})
}

// ---- Window ---------------------------------------------------------------

var notesEditorWrap = st.Of(st.Grow(1), st.Height(0), st.Padding(16, 0, 16, 14))

func (s *noteSession) onEditorKey(key ui.Key, mods ui.Modifiers) bool {
	if s.doc == nil {
		return false
	}
	switch mods {
	case ui.Cmd:
		if key == ui.KeyE {
			s.runEdit(s.doc.ToggleCode)
			return true
		}
	case ui.Cmd | ui.Shift:
		switch key {
		case ui.Key7:
			s.runEdit(func() { s.doc.ToggleList(richtext.Numbers) })
			return true
		case ui.Key8:
			s.runEdit(func() { s.doc.ToggleList(richtext.Bullets) })
			return true
		case ui.Key9:
			s.runEdit(func() { s.doc.ToggleList(richtext.Tasks) })
			return true
		case ui.KeyB:
			s.runEdit(s.doc.ToggleQuote)
			return true
		}
	case ui.Cmd | ui.Alt:
		switch key {
		case ui.Key1:
			s.runEdit(func() { s.doc.SetHeading(1) })
			return true
		case ui.Key2:
			s.runEdit(func() { s.doc.SetHeading(2) })
			return true
		case ui.Key3:
			s.runEdit(func() { s.doc.SetHeading(3) })
			return true
		case ui.Key0:
			s.runEdit(func() { s.doc.SetHeading(0) })
			return true
		case ui.KeyC:
			s.runEdit(s.doc.ToggleCodeBlock)
			return true
		}
	}
	return false
}

func (s *noteSession) view() {
	c := ui.Current()
	s.ctx = c
	t := *ui.DarkTheme()
	t.Background = st.Hex("#1f1f1f")
	t.Surface = st.Hex("#2a2a2c")
	t.SurfaceHover = st.Hex("#333336")
	t.SurfacePressed = st.Hex("#3f3f42")
	t.Border = st.RGBA(255, 255, 255, 0.08)
	t.Text = st.Hex("#f5f5f5")
	t.TextMuted = st.Hex("#8e8e93")
	t.Accent = st.Hex("#6b8afd")
	t.AccentHover = st.Hex("#7d98ff")
	t.AccentPressed = st.Hex("#5a79ec")
	t.AccentText = st.Hex("#ffffff")
	t.Focus = st.Transparent
	t.Radius = 8
	t.FontSize = 14
	c.SetTheme(&t)

	ui.Shortcut(ui.Cmd, ui.KeyF, s.openFind)
	ui.Shortcut(ui.Cmd|ui.Shift, ui.KeyR, s.openRename)
	ui.Shortcut(ui.Cmd, ui.KeyN, func() { s.newNoteFromKey() })
	ui.Shortcut(ui.Cmd, ui.KeyP, func() { s.searchFromKey() })
	ui.Shortcut(ui.Cmd, ui.KeyO, func() { s.openFolderFromKey() })
	ui.Shortcut(ui.Cmd, ui.KeyW, s.requestClose)
	ui.Shortcut(0, ui.KeyF3, func() {
		if s.findOpen.Peek() {
			s.stepFind(false)
		}
	})
	ui.Shortcut(ui.Shift, ui.KeyF3, func() {
		if s.findOpen.Peek() {
			s.stepFind(true)
		}
	})
	ui.Shortcut(0, ui.KeyEscape, func() {
		switch {
		case s.findOpen.Peek():
			s.closeFind()
		case s.renameOpen.Peek():
			s.cancelRename()
		default:
			s.requestClose()
		}
	})

	ui.Column().Style(st.Width(st.Fill), st.Height(st.Fill)).Children(func() {
		s.toolbar()
		ui.Show(s.findOpen, s.findBar)
		ui.Show(s.renameOpen, s.renameBar)
		ui.Box().Style(notesEditorWrap).Children(func() {
			opts := richtext.EditorOptions{
				Label:         "Note",
				OnChange:      s.changed,
				OnLinkCommand: s.openLink,
				OnLink: func(url string) {
					if open := noteOpenableURL(url); open != "" {
						ui.Current().OpenURL(open)
					}
				},
				OnKey: s.onEditorKey,
			}
			ed := richtext.Editor(s.doc, opts)
			ed.AutoFocus()
			s.editor = ed.Style(st.Width(st.Fill), st.Height(st.Fill))
		})
		ui.AlertDialog(s.saveFailed, "NanoCast Notes",
			"This note could not be saved. Close anyway and lose the last changes?",
			ui.AlertButton{Label: "Cancel"},
			ui.AlertButton{Label: "Close Anyway", Destructive: true, OnClick: func() {
				s.closeOK = true
				s.requestClose()
			}},
		)
	})
}

func (s *noteSession) newNoteFromKey() {
	if s.onNewNote != nil {
		s.onNewNote()
	}
}

func (s *noteSession) searchFromKey() {
	if s.onSearch != nil {
		s.onSearch()
	}
}

func (s *noteSession) openFolderFromKey() {
	if s.onOpenFolder != nil {
		if err := s.onOpenFolder(); err != nil {
			log.Printf("notes: open folder: %v", err)
		}
	}
}

func (s *noteSession) requestClose() {
	if s.win != nil {
		s.win.Close()
	}
}

func (s *noteSession) handleClose(e *mygo.CloseEvent) {
	if s.closeOK {
		return
	}
	if !s.flush() {
		e.PreventDefault()
		s.saveFailed.Set(true)
	}
}

// release drops the window's session state after its close.
func (s *noteSession) release() {
	if s.saveCancel != nil {
		s.saveCancel()
		s.saveCancel = nil
	}
	s.win = nil
	s.findInput, s.renameInput = nil, nil
	s.findInputEl, s.renameEl, s.editor = ui.Element{}, ui.Element{}, ui.Element{}
	s.doc = nil
	s.findMatches = nil
	s.ctx = nil
	if activeNotes == s {
		activeNotes = nil
	}
}

func (s *noteSession) setupCallbacks(l *launcher) {
	s.onNewNote = func() { openNewNote(l) }
	s.onSearch = func() {
		l.push(notesSearchScreen(l))
		l.show()
	}
	s.onOpenFolder = func() error {
		if !noteEnsureDir(s.dir) {
			return fmt.Errorf("cannot create notes folder")
		}
		return mygo.Shell.OpenPath(s.dir)
	}
}

func (s *noteSession) createWindow() {
	w := mygo.NewWindow(mygo.WindowOptions{
		Title:       "NanoCast Notes",
		Width:       440,
		Height:      240,
		MinWidth:    360,
		MinHeight:   180,
		AlwaysOnTop: true,
		Content:     ui.View(s.view),
	})
	s.win = w
	w.OnClose(s.handleClose)
	w.OnClosed(func() { s.release() })
	s.updateTitle()
}

func showNotesWindow(s *noteSession) {
	if s.win != nil {
		s.win.Show()
		s.win.Focus()
	}
}

// openNotesLast opens the notes window on the last note (or the newest, or a
// new Untitled note), or shows the window when it is already open.
func openNotesLast(l *launcher) {
	if activeNotes != nil {
		showNotesWindow(activeNotes)
		return
	}
	dir, lastPath := notesDir(l), notesLastPath(l)
	summaries := noteList(dir)
	last := readNoteLastID(lastPath)
	id := ""
	for _, summary := range summaries {
		if summary.id == last {
			id = summary.id
			break
		}
	}
	if id == "" && len(summaries) > 0 {
		id = summaries[0].id
	}
	if id == "" {
		doc, ok := noteCreate(dir, "Untitled", "")
		if !ok {
			return
		}
		id = doc.id
	}
	s := newNoteSession(dir, lastPath)
	if !s.loadID(id) {
		return
	}
	activeNotes = s
	s.setupCallbacks(l)
	s.createWindow()
}

// openNewNote creates an Untitled note and shows it, reusing the open notes
// window when there is one.
func openNewNote(l *launcher) {
	if s := activeNotes; s != nil {
		if !s.flush() {
			if s.ctx != nil {
				s.ctx.Toast("This note could not be saved. Check that the notes folder is writable.")
			}
			return
		}
		doc, ok := noteCreate(s.dir, "Untitled", "")
		if !ok {
			return
		}
		if !s.loadID(doc.id) {
			return
		}
		showNotesWindow(s)
		return
	}
	dir, lastPath := notesDir(l), notesLastPath(l)
	doc, ok := noteCreate(dir, "Untitled", "")
	if !ok {
		return
	}
	s := newNoteSession(dir, lastPath)
	if !s.loadID(doc.id) {
		return
	}
	activeNotes = s
	s.setupCallbacks(l)
	s.createWindow()
}

// openNoteByID opens a note in the notes window, switching notes when it is
// already open.
func openNoteByID(l *launcher, id string) {
	if !noteValidNoteID(id) {
		return
	}
	if s := activeNotes; s != nil {
		if s.id == id {
			s.flush()
			showNotesWindow(s)
			return
		}
		if !s.flush() {
			if s.ctx != nil {
				s.ctx.Toast("This note could not be saved. Check that the notes folder is writable.")
			}
			return
		}
		if !s.loadID(id) {
			return
		}
		showNotesWindow(s)
		return
	}
	s := newNoteSession(notesDir(l), notesLastPath(l))
	if !s.loadID(id) {
		return
	}
	activeNotes = s
	s.setupCallbacks(l)
	s.createWindow()
}
