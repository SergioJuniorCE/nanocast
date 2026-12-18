package main

import (
	"math"
	"testing"
)

func TestWindowSizes(t *testing.T) {
	closeTo := func(a, b float64) bool { return math.Abs(a-b) < 1e-9 }
	number := 0.0
	var ok bool
	if number, ok = wsParseNumber("42"); !ok || number != 42 {
		t.Error("parseNumber 42")
	}
	if number, ok = wsParseNumber("33.5"); !ok || number != 33.5 {
		t.Error("parseNumber 33.5")
	}
	if number, ok = wsParseNumber("0.25"); !ok || number != 0.25 {
		t.Error("parseNumber 0.25")
	}
	for _, bad := range []string{"", "-1", "1e3", "12abc", "100001"} {
		if _, ok := wsParseNumber(bad); ok {
			t.Errorf("parseNumber(%q) should fail", bad)
		}
	}
	if number, ok = wsParseNumber("1."); !ok || number != 1 {
		t.Error("parseNumber 1.")
	}
	if number, ok = wsParseNumber(".5"); !ok || number != 0.5 {
		t.Error("parseNumber .5")
	}

	if v, ok := wsParseValue(" 50% "); !ok || !v.Percent || v.Amount != 50 {
		t.Errorf("parseValue 50%% = %+v %v", v, ok)
	}
	if v, ok := wsParseValue("800"); !ok || v.Percent || v.Amount != 800 {
		t.Errorf("parseValue 800 = %+v %v", v, ok)
	}
	for _, bad := range []string{"101%", "100001", "%", ""} {
		if _, ok := wsParseValue(bad); ok {
			t.Errorf("parseValue(%q) should fail", bad)
		}
	}

	raw := "Left=0%,0%,50%,100%\x00" +
		"Editor=10%, 10%, 80%, 80%\x00" +
		"Small=640,480\x00" +
		"Fraction=33.3%,50%\x00" +
		"; comment\x00" +
		"# comment\x00" +
		"Bad=1,2,3\x00" +
		"Zero=0,100\x00" +
		"TooBig=101%,50%\x00" +
		"Junk=10px,20\x00" +
		"Missing=50%\x00" +
		"=no name\x00" +
		"editor=duplicate ignored\x00"
	presets := wsParseSection(raw)
	if len(presets) != 4 {
		t.Fatalf("parseSection got %d presets: %+v", len(presets), presets)
	}
	if presets[0].Name != "Left" || presets[0].ID != "windowsize:Left" || !presets[0].HasPosition ||
		presets[0].X.Amount != 0 || presets[0].Width.Amount != 50 || !presets[0].Width.Percent {
		t.Errorf("preset 0 = %+v", presets[0])
	}
	if presets[1].Name != "Editor" || presets[1].X.Amount != 10 || presets[1].Height.Amount != 80 {
		t.Errorf("preset 1 = %+v", presets[1])
	}
	if presets[2].Name != "Small" || presets[2].HasPosition || presets[2].Width.Amount != 640 || presets[2].Width.Percent {
		t.Errorf("preset 2 = %+v", presets[2])
	}
	if !(presets[3].Width.Amount > 33.29 && presets[3].Width.Amount < 33.31) || presets[3].Height.Amount != 50 {
		t.Errorf("preset 3 = %+v", presets[3])
	}
	if len(wsParseSection("")) != 0 {
		t.Error("empty section should yield no presets")
	}

	// Newline form works too.
	lines := wsParseSection("Full=0,0,100%,100%\nCentered=800,600\n")
	if len(lines) != 2 || !lines[0].HasPosition || lines[1].HasPosition {
		t.Errorf("newline parse = %+v", lines)
	}

	work := wlRect{100, 50, 1100, 650} // 1000 x 600
	if got := wsResolve(presets[0], work); got != (wlRect{100, 50, 600, 650}) {
		t.Errorf("resolve Left = %+v", got)
	}
	if got := wsResolve(presets[1], work); got != (wlRect{200, 110, 1000, 590}) {
		t.Errorf("resolve Editor = %+v", got)
	}
	if got := wsResolve(presets[2], work); got != (wlRect{280, 110, 920, 590}) {
		t.Errorf("resolve Small = %+v", got)
	}
	// Oversized pixel size clamps to the work area; off-edge positions slide inside.
	oversized := wsParseSection("Big=0,0,5000,5000")[0]
	if got := wsResolve(oversized, work); got != work {
		t.Errorf("resolve Big = %+v", got)
	}
	edge := wsParseSection("Edge=90%,90%,50%,50%")[0]
	if got := wsResolve(edge, work); got != (wlRect{600, 350, 1100, 650}) {
		t.Errorf("resolve Edge = %+v", got)
	}
	empty := wlRect{10, 10, 10, 20}
	if got := wsResolve(presets[0], empty); got != empty {
		t.Errorf("resolve empty work = %+v", got)
	}
	if !closeTo(presets[0].X.Amount, 0) {
		t.Error("x amount")
	}
}
