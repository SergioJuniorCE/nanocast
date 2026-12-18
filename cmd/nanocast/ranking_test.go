package main

import (
	"github.com/egoist/mygo"
	"os"
	"math"
	"path/filepath"
	"strings"
	"testing"
)

func approx(a, b float64) bool { return math.Abs(a-b) < 1e-6*math.Max(1, b) }

func cand(title int64, name string, fre float64, term TermHit) Candidate {
	return Candidate{Title: title, Name: name, Frecency: fre, Term: term}
}

func aliased(c Candidate, hit AliasHit, has bool) Candidate {
	c.Alias = hit
	c.HasAlias = has
	return c
}

func TestRanking(t *testing.T) {
	const t0 = 1700000000.0
	table := Table{}

	// One visit scores 101; it halves every ten days and never drops below 1.
	VisitOpen(table, "app", "co", t0)
	if !approx(Frecency(table["app"].Anchor, t0), 101) {
		t.Errorf("frecency after one visit = %v", Frecency(table["app"].Anchor, t0))
	}
	if !approx(Frecency(table["app"].Anchor, t0+kHalfLife), 50.5) {
		t.Errorf("frecency half life = %v", Frecency(table["app"].Anchor, t0+kHalfLife))
	}
	if Frecency(table["app"].Anchor, t0+1000*kHalfLife) != 1 {
		t.Error("frecency did not floor at 1")
	}
	VisitOpen(table, "app", "co", t0)
	if !approx(Frecency(table["app"].Anchor, t0), 201) {
		t.Errorf("frecency after second visit = %v", Frecency(table["app"].Anchor, t0))
	}

	// Terms: distinct, most recent last, at most three, over-long ignored.
	for _, term := range []string{"a", "b", "c", "a"} {
		VisitOpen(table, "app", term, t0)
	}
	got := table["app"].Terms
	if len(got) != 3 || got[0] != "b" || got[1] != "c" || got[2] != "a" {
		t.Errorf("terms = %v", got)
	}
	VisitOpen(table, "app", strings.Repeat("x", 65), t0)
	if table["app"].Terms[len(table["app"].Terms)-1] != "a" {
		t.Error("over-long term was stored")
	}

	if RecentTerms(table["app"], t0+1) == nil {
		t.Error("recent terms missing")
	}
	if RecentTerms(table["app"], t0+kTermWindow) != nil {
		t.Error("terms did not expire after the window")
	}

	// Round trip; an expired entry is dropped on load.
	VisitOpen(table, "old", "", t0-10000*kHalfLife)
	path := filepath.Join(t.TempDir(), "ranking.tsv")
	if err := SaveRanking(table, path); err != nil {
		t.Fatal(err)
	}
	loaded := LoadRanking(path, t0)
	if len(loaded) != 1 || loaded["old"] != nil || loaded["app"] == nil {
		t.Fatalf("loaded = %v", loaded)
	}
	if !approx(loaded["app"].Anchor, table["app"].Anchor) {
		t.Errorf("anchor round trip %v != %v", loaded["app"].Anchor, table["app"].Anchor)
	}
	lt := loaded["app"].Terms
	if len(lt) != 3 || lt[0] != "b" || lt[1] != "c" || lt[2] != "a" {
		t.Errorf("loaded terms = %v", lt)
	}

	// Term hits against the query.
	terms := []string{"vis", "code"}
	if TermHitOf(terms, "code").Kind != TermExact {
		t.Error("code should be an exact term hit")
	}
	if TermHitOf(terms, "co").Kind != TermPrefix {
		t.Error("co should be a prefix hit")
	}
	if TermHitOf(terms, "visual").Kind != TermOverbounds {
		t.Error("visual should be overbounds")
	}
	if TermHitOf(terms, "visualstudio").Kind != TermNone {
		t.Error("visualstudio ran too far past vis")
	}
	if TermHitOf(nil, "code").Kind != TermNone {
		t.Error("nil terms should miss")
	}

	// A better title match wins over usage...
	if Compare(cand(9, "Alpha", 1, TermHit{}), cand(6, "Beta", 500, TermHit{}), 2) >= 0 {
		t.Error("better title match should win")
	}
	// ...but usage breaks a tie in the title score,
	if Compare(cand(6, "Alpha", 1, TermHit{}), cand(6, "Beta", 500, TermHit{}), 2) <= 0 {
		t.Error("usage should break a title tie")
	}
	// and the app last opened by exactly this query comes first.
	if Compare(cand(6, "Alpha", 101, TermHit{TermExact, 2}), cand(9, "Beta", 1, TermHit{}), 2) >= 0 {
		t.Error("exact past term should win")
	}
	// Names collate numerically.
	if Compare(cand(6, "Item 2", 1, TermHit{}), cand(6, "Item 10", 1, TermHit{}), 2) >= 0 {
		t.Error("Item 2 should come before Item 10")
	}
	if naturalCompare("Item 02", "Item 2") != 0 {
		t.Error("leading zeros should compare numerically equal")
	}
	if naturalCompare("item 10", "ITEM 2") <= 0 {
		t.Error("naturalCompare should be case-blind and numeric")
	}
	if naturalCompare("Über 2", "über 10") >= 0 {
		t.Error("naturalCompare should handle Unicode case and digits")
	}

	// Alias hits are measured on the folded alias.
	if AliasHitOf("vs", "vs") != AliasExact || AliasHitOf("vs", "v") != AliasPrefix ||
		AliasHitOf("vs", "vscode") != AliasNone || AliasHitOf("visual studio code", "visual") != AliasPrefix {
		t.Error("alias hit mismatch")
	}
	// An exact alias outranks everything, even an exact title and past term.
	strong := cand(math.MaxInt64, "Beta", 1000, TermHit{TermExact, 2})
	strong.TitleExact = true
	if Compare(aliased(cand(6, "Alpha", 1, TermHit{}), AliasExact, true), strong, 5) >= 0 {
		t.Error("exact alias should win")
	}
	// An alias prefix sits after exact title/past term and before prefixes/scores.
	prefix := aliased(cand(1, "Alpha", 1, TermHit{}), AliasPrefix, true)
	if Compare(prefix, cand(9, "Beta", 500, TermHit{}), 2) >= 0 {
		t.Error("alias prefix should beat title score")
	}
	if Compare(prefix, cand(9, "Beta", 500, TermHit{TermPrefix, 4}), 2) >= 0 {
		t.Error("alias prefix should beat term prefix")
	}
	if Compare(prefix, cand(9, "Beta", 1, TermHit{TermExact, 2}), 2) <= 0 {
		t.Error("term exact should beat alias prefix")
	}
	exactTitle := cand(math.MaxInt64, "Beta", 1, TermHit{})
	exactTitle.TitleExact = true
	if Compare(prefix, exactTitle, 4) <= 0 {
		t.Error("exact title should beat alias prefix past three chars")
	}
	if Compare(prefix, exactTitle, 3) >= 0 {
		t.Error("alias prefix should beat exact title at three chars")
	}

	// Home view's Recent: newest first, never-opened left out.
	recent := Table{
		"a":     {OpenedAt: 10},
		"b":     {OpenedAt: 30},
		"c":     {OpenedAt: 20},
		"never": {Anchor: 5},
	}
	keys := MostRecent(recent)
	if len(keys) != 3 || keys[0] != "b" || keys[1] != "c" || keys[2] != "a" {
		t.Errorf("MostRecent = %v", keys)
	}
}

// The C++ app wrote launcher-ranking.tsv with a UTF-8 BOM; its first entry
// must survive the move to the Go app.
func TestLoadRankingSkipsCppBOM(t *testing.T) {
	path := filepath.Join(t.TempDir(), "launcher-ranking.tsv")
	data := "\uFEFF1803130805.358\t1797378110.637\tnanocast:window\r\n1803130800.705\t1797378105.984\tnanocast:emoji\temo\r\n"
	if err := os.WriteFile(path, []byte(data), 0o644); err != nil {
		t.Fatal(err)
	}
	loaded := LoadRanking(path, 1797400000)
	if loaded["nanocast:window"] == nil || loaded["nanocast:emoji"] == nil || loaded["nanocast:emoji"].Terms[0] != "emo" {
		t.Fatalf("loaded = %v", loaded)
	}
}

// C++ ranking entries keyed by app ID or name move to the Go row keys.
func TestAdoptAppRankingKeys(t *testing.T) {
	v1, v2 := &Visit{Anchor: 1}, &Visit{Anchor: 2}
	l := &launcher{table: Table{"com.t3tools.t3code": v1, "Brave": v2, "nanocast:emoji": {Anchor: 3}}}
	l.adoptAppRankingKeys([]mygo.InstalledApp{
		{ID: "com.t3tools.t3code", Name: "T3 Code", Path: `shell:AppsFolder\com.t3tools.t3code`},
		{ID: "Brave.X", Name: "Brave", Path: `C:\brave.exe`},
	})
	if l.table[`app:shell:AppsFolder\com.t3tools.t3code`] != v1 || l.table[`app:C:\brave.exe`] != v2 {
		t.Fatalf("table = %v", l.table)
	}
	if l.table["com.t3tools.t3code"] != nil || l.table["Brave"] != nil || l.table["nanocast:emoji"] == nil {
		t.Fatalf("table = %v", l.table)
	}
}
