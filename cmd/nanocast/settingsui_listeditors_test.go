package main

import (
	"testing"

	"github.com/egoist/mygo/ui"
)

func TestAliasesEditor(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	l.apps.Set(installed())
	store := newSUIMemStore()
	store.Set("Aliases", "code", "nanocast:clipboard")
	applied, closed := 0, 0
	settingsUISettingsChangedHook = func() { applied++ }

	ed := newSUIListEditor(l, store, suiTabAliases)
	ed.close = func() { closed++ }
	tt := ui.NewTester(ed.view, 720, 520)
	defer tt.Close()

	if !tt.HasText("code") || !tt.HasText("nanocast:clipboard") || !tt.HasText("Alias") {
		t.Fatalf("aliases list missing entries, texts %q", tt.Texts())
	}
	// Add an alias.
	if err := tt.Click("Add"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Focus("Alias name"); err != nil {
		t.Fatal(err)
	}
	tt.Type("vs")
	if err := tt.Focus("Alias target"); err != nil {
		t.Fatal(err)
	}
	tt.Type("Visual Studio Code")
	if err := tt.Click("Save"); err != nil {
		t.Fatal(err)
	}
	if applied != 1 {
		t.Errorf("apply hook ran %d times after save, want 1", applied)
	}
	entries := store.Entries("Aliases")
	if len(entries) != 2 || entries[0].Key != "code" || entries[1].Key != "vs" || entries[1].Value != "Visual Studio Code" {
		t.Fatalf("stored aliases = %+v", entries)
	}
	if !tt.HasText("Saved.") {
		t.Errorf("missing Saved., texts %q", tt.Texts())
	}
	// Duplicate name is refused.
	tt.Click("Add")
	tt.Focus("Alias name")
	tt.Type("CODE")
	tt.Focus("Alias target")
	tt.Type("Notepad")
	tt.Click("Save")
	if !tt.HasText("A name like this already exists.") {
		t.Errorf("duplicate name message missing, texts %q", tt.Texts())
	}
	if len(store.Entries("Aliases")) != 2 {
		t.Fatalf("duplicate alias was saved: %+v", store.Entries("Aliases"))
	}
	tt.Click("Cancel")
	// Unknown target saves with a warning.
	tt.Click("Add")
	tt.Focus("Alias name")
	tt.Type("mystery")
	tt.Focus("Alias target")
	tt.Type("No Such App")
	tt.Click("Save")
	if !tt.HasText("Warning: no installed app or command matches this target.") {
		t.Errorf("warning missing, texts %q", tt.Texts())
	}
	if len(store.Entries("Aliases")) != 3 {
		t.Fatalf("warning target was not saved: %+v", store.Entries("Aliases"))
	}
	// Select a row and remove it.
	if err := tt.Click("code"); err != nil {
		t.Fatal(err)
	}
	if err := tt.Click("Remove"); err != nil {
		t.Fatal(err)
	}
	entries = store.Entries("Aliases")
	if len(entries) != 2 || entries[0].Key != "vs" {
		t.Fatalf("after remove, aliases = %+v", entries)
	}
	if applied != 3 {
		t.Errorf("apply hook ran %d times, want 3", applied)
	}
	if !tt.HasText("Removed.") {
		t.Errorf("missing Removed., texts %q", tt.Texts())
	}
	tt.Key(0, ui.KeyEscape)
	if closed != 1 {
		t.Errorf("Escape closed %d times, want 1", closed)
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once outside a binding at %v", u)
	}
}

func TestQuicklinksEditor(t *testing.T) {
	installSUITestHooks(t)
	l := testLauncher(t)
	store := newSUIMemStore()
	opened := ""
	settingsUIOpenQuicklinkHook = func(target string) error {
		opened = target
		return nil
	}
	ed := newSUIListEditor(l, store, suiTabQuicklinks)
	tt := ui.NewTester(ed.view, 720, 520)
	defer tt.Close()

	if !tt.HasText("URL or path") || !tt.HasText("Test/Open") {
		t.Fatalf("quicklinks editor missing texts, texts %q", tt.Texts())
	}
	tt.Click("Add")
	tt.Focus("Quicklink name")
	tt.Type("Google")
	tt.Focus("Quicklink target")
	tt.Type("https://example.com/?q={query}")
	tt.Click("Save")
	entries := store.Entries("Quicklinks")
	if len(entries) != 1 || entries[0].Key != "Google" || entries[0].Value != "https://example.com/?q={query}" {
		t.Fatalf("stored quicklinks = %+v", entries)
	}
	// A target that doesn't look like a link still saves, with a warning.
	tt.Click("Add")
	tt.Focus("Quicklink name")
	tt.Type("Bad")
	tt.Focus("Quicklink target")
	tt.Type("not a link")
	tt.Click("Save")
	if !tt.HasText("Warning: this doesn't look like a URL, path, or placeholder.") {
		t.Errorf("quicklink warning missing, texts %q", tt.Texts())
	}
	if len(store.Entries("Quicklinks")) != 2 {
		t.Fatalf("quicklink with warning was not saved")
	}
	// Test/Open expands and opens the selected quicklink.
	tt.Click("Google")
	if err := tt.Click("Test/Open"); err != nil {
		t.Fatal(err)
	}
	if opened != "https://example.com/?q=" {
		t.Errorf("opened quicklink %q, want https://example.com/?q=", opened)
	}
	// Remove Bad, then switch tabs and back.
	tt.Click("Bad")
	tt.Click("Remove")
	entries = store.Entries("Quicklinks")
	if len(entries) != 1 || entries[0].Key != "Google" {
		t.Fatalf("after remove, quicklinks = %+v", entries)
	}
	tt.Click("Aliases")
	if !tt.HasText("Alias") || tt.HasText("Test/Open") {
		t.Errorf("switching to Aliases did not change the tab, texts %q", tt.Texts())
	}
	tt.Click("Quicklinks")
	if !tt.HasText("Google") {
		t.Errorf("switching back lost quicklinks, texts %q", tt.Texts())
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once outside a binding at %v", u)
	}
}
