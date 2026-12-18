package main

import (
	"os"
	"path/filepath"
	"slices"
	"testing"
)

func fallbackIDs(entries []fallbacksEntry) []string {
	var out []string
	for _, e := range entries {
		out = append(out, e.id)
	}
	return out
}

func TestFallbacksParseItems(t *testing.T) {
	if len(fallbacksParseItems("")) != 0 {
		t.Error("empty items should parse to none")
	}
	if len(fallbacksParseItems("  , , ")) != 0 {
		t.Error("blank items should parse to none")
	}
	parsed := fallbacksParseItems(" nanocast:files , , NANOCAST:SNIPPETS, nanocast:files ")
	want := []string{"nanocast:files", "NANOCAST:SNIPPETS"}
	if !slices.Equal(parsed, want) {
		t.Errorf("parseItems = %q, want %q", parsed, want)
	}
}

func TestFallbacksResolve(t *testing.T) {
	links := []fallbacksQuicklink{
		{id: "quicklink:Search Google", takesArgument: true},
		{id: "quicklink:Notes", takesArgument: false},
		{id: "quicklink:Maps", takesArgument: true},
	}
	defaults := fallbacksResolve("", true, links)
	wantDefaults := []string{"nanocast:quick-ai", "nanocast:snippets", "nanocast:files",
		"quicklink:Search Google", "quicklink:Maps"}
	if !slices.Equal(fallbackIDs(defaults), wantDefaults) {
		t.Errorf("defaults = %q, want %q", fallbackIDs(defaults), wantDefaults)
	}
	if defaults[0].kind != fallbacksKindQuickAI || defaults[1].kind != fallbacksKindSnippets ||
		defaults[2].kind != fallbacksKindFiles || defaults[3].kind != fallbacksKindQuicklink ||
		defaults[3].quicklink != 0 || defaults[4].quicklink != 2 {
		t.Errorf("default kinds = %+v", defaults)
	}
	if got := fallbacksResolve("   ", false, links); !slices.Equal(fallbackIDs(got),
		[]string{"nanocast:snippets", "nanocast:files", "quicklink:Search Google", "quicklink:Maps"}) {
		t.Errorf("defaults without AI = %q", fallbackIDs(got))
	}
	custom := fallbacksResolve("nanocast:files, quicklink:Search Google, nanocast:quick-ai, nanocast:nope, quicklink:Notes", true, links)
	if !slices.Equal(fallbackIDs(custom), []string{"nanocast:files", "quicklink:Search Google", "nanocast:quick-ai"}) {
		t.Errorf("custom = %q", fallbackIDs(custom))
	}
	if got := fallbacksResolve("nanocast:quick-ai, nanocast:files", false, links); !slices.Equal(fallbackIDs(got), []string{"nanocast:files"}) {
		t.Errorf("custom AI off = %q", fallbackIDs(got))
	}
	if got := fallbacksResolve("quicklink:Search Google, nanocast:files", true, links); !slices.Equal(fallbackIDs(got), []string{"quicklink:Search Google", "nanocast:files"}) {
		t.Errorf("custom order = %q", fallbackIDs(got))
	}
	if got := fallbacksSectionTitle("cats"); got != `Use "cats" with...` {
		t.Errorf("sectionTitle = %q", got)
	}
}

func TestFallbacksRowsAfterResults(t *testing.T) {
	dir := t.TempDir()
	settings := "[Quicklinks]\nSearch Google=https://www.google.com/search?q={query}\nNotes=C:\\Notes\n"
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte(settings), 0o644); err != nil {
		t.Fatal(err)
	}
	l := newLauncherWith(dir)
	// Simulate the snippets/files features being present (owned by other files).
	l.commands = append(l.commands,
		command{id: fallbacksSnippetsID, title: "Search Snippets", keepOpen: true, run: func() error { return nil }},
		command{id: fallbacksFilesID, title: "Search Files", keepOpen: true, run: func() error { return nil }},
	)
	l.apps.Set(installed())
	l.hide = func() {}
	l.query.Set("cats")
	rs := l.filterResults()
	if len(rs) == 0 {
		t.Fatal("no results")
	}
	section := fallbacksSectionTitle("cats")
	var fallbackTitles []string
	seenFallback := false
	for _, r := range rs {
		isFallback := r.key == "fallback:"+fallbacksSnippetsID || r.key == "fallback:"+fallbacksFilesID ||
			r.key == "fallback:quicklink:Search Google"
		if isFallback {
			seenFallback = true
			fallbackTitles = append(fallbackTitles, r.title)
			if len(fallbackTitles) == 1 && r.section != section {
				t.Errorf("first fallback section = %q, want %q", r.section, section)
			}
			if len(fallbackTitles) > 1 && r.section != "" {
				t.Errorf("later fallback repeated section: %+v", r)
			}
		} else if seenFallback {
			t.Errorf("row %q appears after fallback rows", r.title)
		}
	}
	want := []string{"Search Snippets", "Search Files", "Search Google"}
	if !slices.Equal(fallbackTitles, want) {
		t.Errorf("fallback rows = %q, want %q (all: %v)", fallbackTitles, want, titleList(rs))
	}
	if fallbackTitles == nil {
		t.Error("no fallback rows")
	}

	// A quicklink without a placeholder ("Notes") is never a fallback.
	l2 := newLauncherWith(dir)
	l2.apps.Set(installed())
	l2.hide = func() {}
	l2.query.Set("cats")
	rs = l2.filterResults()
	for _, r := range rs {
		if r.key == "fallback:quicklink:Notes" {
			t.Errorf("unexpected fallback row %+v", r)
		}
	}
	foundQuicklink := false
	for _, r := range rs {
		if r.key == "fallback:quicklink:Search Google" {
			foundQuicklink = true
		}
	}
	if !foundQuicklink {
		t.Errorf("quicklink fallback row missing: %v", titleList(rs))
	}
}

func TestFallbackScreenStartsWithQuery(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	l.query.Set("zzqx report")
	var row *result
	for _, r := range l.filterResults() {
		if r.key == "fallback:"+fallbacksFilesID {
			row = &r
		}
	}
	if row == nil {
		t.Fatalf("no Search Files fallback in %v", titleList(l.filterResults()))
	}
	l.runItem(*row)
	if l.topScreen() == nil || l.query.Peek() != "zzqx report" {
		t.Errorf("screen=%v query=%q", l.topScreen(), l.query.Peek())
	}
}
