package fuzzy

import (
	"math"
	"strings"
	"testing"
)

func score(q, t string) int64 {
	o, ok := Match(Text(q), Text(t))
	if !ok {
		return -1
	}
	return o.Value()
}

func TestNormalized(t *testing.T) {
	for raw, want := range map[string]string{
		"Café":    "cafe",
		"ＡＢＣ":     "abc",
		"Ünïcödé": "unicode",
	} {
		if got := Normalized(raw); got != want {
			t.Errorf("Normalized(%q) = %q, want %q", raw, got, want)
		}
	}
}

func TestMatchScores(t *testing.T) {
	if got := score("chrome", "Chrome"); got != math.MaxInt64 {
		t.Errorf("exact match = %d, want max", got)
	}
	if got := score("xyz", "Google Chrome"); got != -1 {
		t.Errorf("miss = %d, want -1", got)
	}
	if got := score("gc", "Google Chrome"); got != 6 {
		t.Errorf("gc score = %d, want 6", got)
	}
	// A word start outscores the same letters mid-word.
	if score("code", "Visual Studio Code") <= score("code", "Barcode") {
		t.Error("word start did not outscore mid-word match")
	}
	// Camel humps count as word starts.
	if got := score("vsc", "VisualStudioCode"); got != 8 {
		t.Errorf("camel hump score = %d, want 8", got)
	}
	if got := score("vsc", "visualstudiocode"); got != 6 {
		t.Errorf("flat score = %d, want 6", got)
	}
	// A query separator with nothing to land on is skipped, not a miss.
	o, ok := Match(Text("vs code"), Text("VSCode"))
	if !ok || o.Skipped != 1 {
		t.Errorf("vs code over VSCode = %+v ok=%v, want skipped 1", o, ok)
	}
	// Medium sensitivity.
	o, _ = Match(Text("gc"), Text("Google Chrome"))
	if !Accepts(o, 2) {
		t.Error("gc should be accepted")
	}
	if Accepts(Outcome{Score: 5}, 6) {
		t.Error("score 5 at length 6 should be rejected")
	}
	// 1-2 letter queries with separators.
	if o, ok := Match(Text("a"), Text("apple")); !ok || o.Score != 4 {
		t.Errorf("a over apple = %+v ok=%v, want score 4", o, ok)
	}
	if _, ok := Match(Text("a"), Text("xyz")); ok {
		t.Error("a over xyz should miss")
	}
	if o, ok := Match(Text(" a"), Text("apple")); !ok || o.Skipped != 1 || o.Score != 4 {
		t.Errorf("' a' over apple = %+v ok=%v", o, ok)
	}
	// Targets longer than the stack buffer.
	long := strings.Repeat("x", 300) + " needle"
	if o, ok := Match(Text("ndl"), Text(long)); !ok || o.Score != 6 {
		t.Errorf("ndl over long target = %+v ok=%v, want score 6", o, ok)
	}
	// Camel humps past index 64 (overflow slice) and single-char scoring.
	longCamel := strings.Repeat("a", 70) + "FooBar"
	if o, ok := Match(Text("fb"), Text(longCamel)); !ok || o.Score != 5 {
		t.Errorf("fb over longCamel = %+v ok=%v, want score 5", o, ok)
	}
	if o, ok := Match(Text("c"), Text("VisualStudioCode")); !ok || o.Score != 3 {
		t.Errorf("single-char hump match = %+v ok=%v, want score 3", o, ok)
	}
	if o, ok := Match(Text("d"), Text("VisualStudioCode")); !ok || o.Score != 2 {
		t.Errorf("single-char mid-word match = %+v ok=%v, want score 2", o, ok)
	}
	// Non-ASCII target matched by ASCII query.
	if o, ok := Match(Text("caf"), Text("Café Reader")); !ok || o.Score != 8 {
		t.Errorf("caf over Café Reader = %+v ok=%v, want score 8", o, ok)
	}
}
