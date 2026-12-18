package main

import (
	"strings"
	"testing"
)

func emojiTestTable(t *testing.T) *emojiTable {
	t.Helper()
	table, err := emojiLoadTable()
	if err != nil {
		t.Fatalf("load emoji table: %v", err)
	}
	return table
}

func TestEmojiCatalogAndSearch(t *testing.T) {
	table := emojiTestTable(t)
	if table.count() <= 1500 {
		t.Fatalf("emoji count = %d", table.count())
	}
	ids := map[string]bool{}
	sawZWJ := false
	for i := uint32(0); i < uint32(table.count()); i++ {
		e := table.at(i)
		if e.glyph == "" || e.name == "" {
			t.Fatalf("entry %d = %+v", i, e)
		}
		for _, r := range e.glyph {
			if r >= 0x1F3FB && r <= 0x1F3FF {
				t.Fatalf("entry %d has skin-tone modifier: %q", i, e.glyph)
			}
			if r == 0x200D {
				sawZWJ = true
			}
		}
		key := emojiID(table, i)
		if !strings.HasPrefix(key, "emoji:") {
			t.Fatalf("id %q", key)
		}
		if got := emojiGlyphFromID(key); got != e.glyph {
			t.Fatalf("glyphFromID(%q) = %q, want %q", key, got, e.glyph)
		}
		if ids[key] {
			t.Fatalf("duplicate id %q", key)
		}
		ids[key] = true
	}
	if !sawZWJ {
		t.Error("catalog has no ZWJ sequence")
	}

	topFor := func(q string) string {
		t.Helper()
		hits := emojiSearch(table, q, Text(q), nil, 0)
		if len(hits) == 0 {
			t.Fatalf("no hits for %q", q)
		}
		return table.at(hits[0].index).glyph
	}
	cases := map[string]string{
		"grinning face": "\U0001F600",
		"cat":           "\U0001F408",
		"cat face":      "\U0001F431",
		"kitten":        "\U0001F431",
		"rocket":        "\U0001F680",
		"launch":        "\U0001F680",
		":kitten:":      "\U0001F431",
	}
	for q, want := range cases {
		if got := topFor(q); got != want {
			t.Errorf("topFor(%q) = %q, want %q", q, got, want)
		}
	}
	if hits := emojiSearch(table, "", Text(""), nil, 0); len(hits) != 0 {
		t.Errorf("empty query hits = %v", hits)
	}
	if hits := emojiSearch(table, "zzzzzz", Text("zzzzzz"), nil, 0); len(hits) != 0 {
		t.Errorf("zzzzzz hits = %v", hits)
	}

	for i := uint32(0); i < uint32(table.count()); i++ {
		if table.at(i).glyph == "\U0001F600" {
			if got := emojiID(table, i); got != "emoji:1f600" {
				t.Errorf("id = %q", got)
			}
			if got := emojiGlyphFromID("emoji:1f600"); got != "\U0001F600" {
				t.Errorf("glyphFromID = %q", got)
			}
			if got := emojiDisplayName(table, i); got != "Grinning face" {
				t.Errorf("displayName = %q", got)
			}
		}
	}
	if got := emojiGlyphFromID("emoji:not-hex"); got != "" {
		t.Errorf("not-hex glyph = %q", got)
	}
	if got := emojiGlyphFromID("clip:foo"); got != "" {
		t.Errorf("clip glyph = %q", got)
	}

	var visits Table = map[string]*Visit{}
	VisitOpen(visits, "emoji:1f600", "", 1000)
	VisitOpen(visits, "emoji:1f602", "", 1060)
	VisitOpen(visits, "some.app", "", 1000)
	rec := emojiRecent(table, visits, 1200)
	if len(rec) != 2 {
		t.Fatalf("recent = %v", rec)
	}
	if table.at(rec[0]).glyph != "\U0001F602" || table.at(rec[1]).glyph != "\U0001F600" {
		t.Errorf("recent order = %q, %q", table.at(rec[0]).glyph, table.at(rec[1]).glyph)
	}
	if got := emojiRecent(table, visits, 1e12); len(got) != 0 {
		t.Errorf("old recent = %v", got)
	}
}

func TestEmojiScreenAndPersistence(t *testing.T) {
	l := testLauncher(t)
	l.emojiOpenScreen()
	sc := l.topScreen()
	if sc == nil || sc.title != "Emoji" || sc.placeholder != "Search emoji…" {
		t.Fatalf("emoji screen = %+v", sc)
	}
	l.query.Set("grinning face")
	rs := l.filterResults()
	if len(rs) == 0 || !strings.Contains(rs[0].title, "Grinning face") ||
		rs[0].key != "emoji:1f600" || rs[0].action != "Paste Emoji" {
		t.Errorf("grinning rows = %+v", rs)
	}
	if !rs[0].record {
		t.Error("emoji row does not record visits")
	}
	l.pop()
	if sc.onClose == nil {
		t.Error("emoji screen has no onClose")
	}
}

func TestEmojiRowActionMenu(t *testing.T) {
	table := emojiTestTable(t)
	l := testLauncher(t)
	hidden := 0
	copied := ""
	l.hide = func() { hidden++ }
	l.copyText = func(s string) { copied = s }
	st := &emojiScreenState{l: l, table: table}
	rows := st.items("grinning")
	if len(rows) == 0 {
		t.Fatal("no emoji rows")
	}
	acts := rows[0].actions
	if len(acts) != 2 || acts[0].id != "paste" || acts[0].label != "Paste" ||
		acts[1].id != "copy" || acts[1].label != "Copy" {
		t.Fatalf("emoji actions = %v", actionLabels(acts))
	}
	glyph := table.at(0).glyph
	// The row title begins with the glyph; the copy action copies it and hides.
	wantGlyph := strings.SplitN(strings.TrimLeft(rows[0].title, " "), "  ", 2)[0]
	if err := acts[1].run(); err != nil {
		t.Fatal(err)
	}
	if copied != wantGlyph || hidden != 1 {
		t.Errorf("emoji copy = %q hidden=%d, want %q hidden=1", copied, hidden, wantGlyph)
	}
	_ = glyph
}
