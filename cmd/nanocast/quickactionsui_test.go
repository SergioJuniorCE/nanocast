package main

import (
	"testing"

	"github.com/egoist/mygo/ui"
)

func TestQuickActionPanelViewHeadless(t *testing.T) {
	p := quickActionPanelState{
		title:   ui.NewSignal("Rewrite"),
		result:  ui.NewSignal("Rewritten text"),
		working: ui.NewSignal(false),
	}
	tt := ui.NewTester(p.view, 440, 240)
	tt.Frame()
	for _, want := range []string{"Rewrite", "Rewritten text", "Replace", "Copy", "Close"} {
		if !tt.HasText(want) {
			t.Errorf("panel missing %q, texts %v", want, tt.Texts())
		}
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
	p.working.Set(true)
	p.result.Set("")
	tt.Frame()
	if !tt.HasText("Working...") || tt.HasText("Rewritten text") {
		t.Errorf("working state texts = %v", tt.Texts())
	}
}
