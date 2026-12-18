package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/egoist/mygo/ui"
	"github.com/egoist/mygo/ui/richtext"
)

func notesTestSession(t *testing.T, source string) (*noteSession, *ui.Tester) {
	t.Helper()
	dir := filepath.Join(t.TempDir(), "notes")
	if !noteSave(dir, "Untitled.md", source) {
		t.Fatal("save test note failed")
	}
	s := newNoteSession(dir, filepath.Join(filepath.Dir(dir), "notes-last.txt"))
	if !s.loadID("Untitled.md") {
		t.Fatal("load test note failed")
	}
	t.Cleanup(s.release)
	tt := ui.NewTester(s.view, 640, 440)
	tt.Frame()
	return s, tt
}

func TestNotesCommandsAndScreen(t *testing.T) {
	l := testLauncher(t)
	seen := map[string]bool{}
	for _, cmd := range l.featureCommands() {
		seen[cmd.id] = true
		if cmd.id == "nanocast:search-notes" && !cmd.keepOpen {
			t.Error("Search Notes command does not keepOpen")
		}
	}
	for _, id := range []string{"nanocast:notes", "nanocast:new-note", "nanocast:search-notes"} {
		if !seen[id] {
			t.Errorf("missing notes command %q", id)
		}
	}
	dir := notesDir(l)
	if !noteSave(dir, "Untitled.md", "Alpha Project\nbody beta") {
		t.Fatal("save note failed")
	}
	if !noteSave(dir, "Other.md", "body about alpha") {
		t.Fatal("save other note failed")
	}
	cmd := l.commandByID("nanocast:search-notes")
	if cmd == nil {
		t.Fatal("Search Notes command not registered")
	}
	if err := cmd.run(); err != nil {
		t.Fatal(err)
	}
	sc := l.topScreen()
	if sc == nil || sc.title != "Notes" || sc.placeholder != "Search notes…" {
		t.Fatalf("notes screen = %+v", sc)
	}
	rows := l.screenResults(sc, "")
	if len(rows) != 2 || rows[0].section != "Notes" || rows[0].right != "Note" {
		t.Fatalf("empty notes rows = %+v", rows)
	}
	if rows[0].title != "Alpha Project" && rows[0].title != "Other" {
		t.Errorf("unexpected note title %q", rows[0].title)
	}
	rows = l.screenResults(sc, "alpha")
	if len(rows) != 2 || rows[0].title != "Alpha Project" || rows[1].title != "Other" {
		t.Errorf("alpha notes rows = %v", titleList(rows))
	}
	found := map[string]string{}
	for _, r := range rows {
		found[r.title] = r.key
	}
	if _, ok := found["Alpha Project"]; !ok {
		t.Errorf("title match missing from %v", titleList(rows))
	}
	if _, ok := found["Other"]; !ok {
		t.Errorf("body match missing from %v", titleList(rows))
	}
	if !l.pop() {
		t.Fatal("pop notes screen failed")
	}
	if l.topScreen() != nil {
		t.Error("screen still pushed after pop")
	}
}

func TestNotesEditorFormattingAndSave(t *testing.T) {
	s, tt := notesTestSession(t, "")
	if err := tt.Focus("Note"); err != nil {
		t.Fatal(err)
	}
	tt.Type("Hello world")
	tt.Frame()
	if got := s.doc.Text().PlainText(); got != "Hello world" {
		t.Fatalf("typed text = %q", got)
	}
	if !s.dirty {
		t.Error("typing did not mark the note dirty")
	}
	if got := s.title(); got != "Hello world" {
		t.Errorf("title = %q, want Hello world", got)
	}

	s.doc.SetSelection(0, 5)
	tt.Frame()
	if err := tt.Click("B"); err != nil {
		t.Fatal(err)
	}
	if f := s.doc.Formatting(); f.Bold != richtext.FormatOn {
		t.Errorf("B left formatting %+v", f)
	}
	if md := s.doc.Text().Markdown(); !strings.Contains(md, "**Hello**") {
		t.Errorf("Markdown after bold = %q", md)
	}

	s.doc.SetSelection(6, 11)
	if err := tt.Click("I"); err != nil {
		t.Fatal(err)
	}
	if f := s.doc.Formatting(); f.Italic != richtext.FormatOn {
		t.Errorf("I left formatting %+v", f)
	}

	s.doc.SetSelection(0, 0)
	if err := tt.Click("H"); err != nil {
		t.Fatal(err)
	}
	if got := s.doc.Formatting().Paragraph.Heading; got != 1 {
		t.Errorf("H left heading %d", got)
	}

	s.doc.SetSelection(6, 6)
	if err := tt.Click("List"); err != nil {
		t.Fatal(err)
	}
	if got := s.doc.Formatting().Paragraph.List; got != richtext.Bullets {
		t.Errorf("List left list %v", got)
	}
	if err := tt.Click("Checklist"); err != nil {
		t.Fatal(err)
	}
	if got := s.doc.Formatting().Paragraph.List; got != richtext.Tasks {
		t.Errorf("Checklist left list %v", got)
	}

	s.doc.SetSelection(6, 11)
	if err := tt.Click("Code"); err != nil {
		t.Fatal(err)
	}
	if f := s.doc.Formatting(); f.Code != richtext.FormatOn {
		t.Errorf("Code left formatting %+v", f)
	}

	// The debounced save writes the Markdown source.
	tt.Advance(400 * time.Millisecond)
	saved, ok := noteRead(s.dir, "Untitled.md")
	if !ok {
		t.Fatal("saved note unreadable")
	}
	if !strings.Contains(saved, "Hello") || !strings.Contains(saved, "- [ ]") && !strings.Contains(saved, "- [x]") {
		t.Errorf("saved Markdown = %q", saved)
	}
	if s.dirty {
		t.Error("note still dirty after debounce save")
	}

	// Ctrl+E toggles inline code at the editor, which kept the focus after
	// the toolbar buttons.
	s.doc.SetSelection(0, 5)
	tt.Frame()
	tt.Key(ui.Cmd, ui.KeyE)
	if f := s.doc.Formatting(); f.Code != richtext.FormatOn {
		t.Errorf("Ctrl+E left formatting %+v", f)
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("untracked reads: %v", u)
	}
}

func TestNotesFindBar(t *testing.T) {
	s, tt := notesTestSession(t, "one two one three one")
	s.doc.SetSelection(0, 0)
	tt.Frame()
	tt.Key(ui.Cmd, ui.KeyF)
	tt.Frame()
	if !tt.HasText("Prev") || !tt.HasText("Next") {
		t.Fatalf("find bar missing, texts %q", tt.Texts())
	}
	if err := tt.Focus("Find in note"); err != nil {
		t.Fatal(err)
	}
	tt.Type("one")
	tt.Frame()
	if a, z := s.doc.Selection(); a != 0 || z != 3 {
		t.Errorf("first find selection = %d,%d, want 0,3", a, z)
	}
	if !tt.HasText("1/3") {
		t.Errorf("find count missing, texts %q", tt.Texts())
	}
	tt.Key(0, ui.KeyEnter)
	if a, z := s.doc.Selection(); a != 8 || z != 11 {
		t.Errorf("second find selection = %d,%d, want 8,11", a, z)
	}
	if !tt.HasText("2/3") {
		t.Errorf("find count after next, texts %q", tt.Texts())
	}
	tt.Key(ui.Shift, ui.KeyEnter)
	if a, z := s.doc.Selection(); a != 0 || z != 3 {
		t.Errorf("previous find selection = %d,%d, want 0,3", a, z)
	}
	tt.Key(0, ui.KeyEscape)
	tt.Frame()
	if tt.HasText("Prev") || tt.HasText("Next") {
		t.Errorf("find bar still shown, texts %q", tt.Texts())
	}

	// Opening find with a selection pre-fills the query.
	s.doc.SetSelection(8, 11)
	tt.Frame()
	tt.Key(ui.Cmd, ui.KeyF)
	tt.Frame()
	if got := s.findQuery.Peek(); got != "one" {
		t.Errorf("find query prefill = %q", got)
	}
	tt.Key(0, ui.KeyEscape)
	tt.Frame()
}

func TestNotesRenameBar(t *testing.T) {
	s, tt := notesTestSession(t, "body")
	tt.Key(ui.Cmd|ui.Shift, ui.KeyR)
	tt.Frame()
	if !tt.HasText("Rename") || !tt.HasText("Cancel") {
		t.Fatalf("rename bar missing, texts %q", tt.Texts())
	}
	if err := tt.Focus("Note title"); err != nil {
		t.Fatal(err)
	}
	// Select all and replace the title.
	if s.renameInput == nil {
		t.Fatal("rename input not recorded")
	}
	s.renameInput.SetTextSelection(0, len([]rune(s.renameText.Peek())))
	tt.Type("Project Plan")
	tt.Key(0, ui.KeyEnter)
	tt.Frame()
	if s.id != "Project Plan.md" {
		t.Errorf("renamed id = %q", s.id)
	}
	if _, err := os.Stat(filepath.Join(s.dir, "Project Plan.md")); err != nil {
		t.Errorf("renamed file missing: %v", err)
	}
	if _, err := os.Stat(filepath.Join(s.dir, "Untitled.md")); err == nil {
		t.Error("old note file still exists")
	}
	if s.title() != "Project Plan" || tt.HasText("Note title") {
		t.Errorf("after rename title %q texts %q", s.title(), tt.Texts())
	}

	// An invalid title shows the error and leaves the bar open.
	tt.Key(ui.Cmd|ui.Shift, ui.KeyR)
	tt.Frame()
	tt.Focus("Note title")
	s.renameInput.SetTextSelection(0, len([]rune(s.renameText.Peek())))
	tt.Type("..")
	tt.Key(0, ui.KeyEnter)
	tt.Frame()
	if !tt.HasText("That title cannot be used, or the note could not be renamed.") {
		t.Errorf("rename error missing, texts %q", tt.Texts())
	}
	if s.id != "Project Plan.md" {
		t.Errorf("invalid rename changed id to %q", s.id)
	}
	tt.Key(0, ui.KeyEscape)
	tt.Frame()
	if tt.HasText("Note title") {
		t.Errorf("rename bar still open after Escape, texts %q", tt.Texts())
	}
}

func TestNotesLinkPopover(t *testing.T) {
	s, tt := notesTestSession(t, "click here")
	s.doc.SetSelection(0, 5)
	tt.Frame()
	if err := tt.Click("Link"); err != nil {
		t.Fatal(err)
	}
	tt.Frame()
	if err := tt.Focus("Link URL"); err != nil {
		t.Fatalf("link popover input missing: %v (texts %q)", err, tt.Texts())
	}
	tt.Type("https://example.com")
	tt.Key(0, ui.KeyEnter)
	tt.Frame()
	if got := s.doc.Formatting().Link; got != "https://example.com" {
		t.Errorf("link = %q", got)
	}
	if md := s.doc.Text().Markdown(); !strings.Contains(md, "[click](https://example.com)") {
		t.Errorf("link Markdown = %q", md)
	}
}

func TestNotesReleaseDropsState(t *testing.T) {
	s, _ := notesTestSession(t, "body")
	activeNotes = s
	s.release()
	if activeNotes != nil {
		t.Error("activeNotes not cleared on release")
	}
	if s.doc != nil {
		t.Error("document not released")
	}
}

func TestNotesOpenFolderAndSwitch(t *testing.T) {
	s, _ := notesTestSession(t, "body")
	opened := ""
	s.onOpenFolder = func() error { opened = s.dir; return nil }
	s.openFolderFromKey()
	if opened != s.dir {
		t.Errorf("open folder = %q, want %q", opened, s.dir)
	}
	// Loading another note switches the same session and resets find/rename.
	s.findOpen.Set(true)
	s.renameOpen.Set(true)
	if _, ok := noteCreate(s.dir, "Second", "second body"); !ok {
		t.Fatal("create second note failed")
	}
	if !s.loadID("Second.md") {
		t.Fatal("load second note failed")
	}
	if s.id != "Second.md" || s.findOpen.Peek() || s.renameOpen.Peek() {
		t.Errorf("after switch id=%q find=%v rename=%v", s.id, s.findOpen.Peek(), s.renameOpen.Peek())
	}
}

func TestNotesRowActionMenu(t *testing.T) {
	savedConfirm := noteConfirmTrash
	t.Cleanup(func() { noteConfirmTrash = savedConfirm })
	l := testLauncher(t)
	dir := notesDir(l)
	if !noteSave(dir, "Alpha.md", "Alpha body") {
		t.Fatal("save note failed")
	}
	hidden := 0
	copied := ""
	l.hide = func() { hidden++ }
	l.copyText = func(s string) { copied = s }
	sc := notesSearchScreen(l)
	l.push(sc)
	rows := l.filterResults()
	if len(rows) != 1 {
		t.Fatalf("notes rows = %+v", rows)
	}
	acts := rows[0].actions
	if len(acts) != 3 || acts[0].label != "Open" || acts[1].label != "Copy contents" || acts[2].label != "Delete note" {
		t.Fatalf("notes actions = %v", actionLabels(acts))
	}
	if err := acts[1].run(); err != nil || copied != "Alpha body" || hidden != 1 {
		t.Errorf("copy contents = %q hidden=%d err=%v", copied, hidden, err)
	}
	// Cancelling the delete confirmation leaves the note in place.
	asked := ""
	noteConfirmTrash = func(title string) bool { asked = title; return false }
	if err := acts[2].run(); err != nil {
		t.Fatal(err)
	}
	if asked != "Alpha" {
		t.Errorf("delete confirmation asked for %q", asked)
	}
	if _, ok := noteRead(dir, "Alpha.md"); !ok {
		t.Error("cancelled delete removed note")
	}
}
