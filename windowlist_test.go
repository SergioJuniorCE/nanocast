package main

import "testing"

func TestWindowList(t *testing.T) {
	open := func() switchFacts { return switchFacts{visible: true, hasTitle: true} }
	if !switchEligible(open()) {
		t.Error("open window should be eligible")
	}
	check := func(name string, mutate func(*switchFacts), want bool) {
		t.Helper()
		f := open()
		mutate(&f)
		if got := switchEligible(f); got != want {
			t.Errorf("%s: eligible=%v want %v", name, got, want)
		}
	}
	check("invisible", func(f *switchFacts) { f.visible = false }, false)
	check("cloaked", func(f *switchFacts) { f.cloaked = true }, false)
	check("tool window", func(f *switchFacts) { f.toolWindow = true }, false)
	check("app window overrides tool", func(f *switchFacts) { f.toolWindow = true; f.appWindow = true }, true)
	check("owned", func(f *switchFacts) { f.owned = true }, false)
	check("no title", func(f *switchFacts) { f.hasTitle = false }, false)
	check("self", func(f *switchFacts) { f.self = true }, false)

	// Empty query: every item in recency order.
	a := switchMakeItem("Visual Studio Code", "Code")
	b := switchMakeItem("Terminal", "Windows Terminal")
	c := switchMakeItem("Browser", "Firefox")
	items := []switchItem{a, b, c}
	if got := switchSearch(items, Text("")); len(got) != 3 || got[0] != 0 || got[1] != 1 || got[2] != 2 {
		t.Errorf("empty query = %v", got)
	}

	// Title and process name both match; a better title hit leads.
	if got := switchSearch(items, Text("fire")); len(got) != 1 || got[0] != 2 {
		t.Errorf("fire = %v", got)
	}
	if got := switchSearch(items, Text("code")); len(got) != 1 || got[0] != 0 {
		t.Errorf("code = %v", got)
	}
	if got := switchSearch(items, Text("terminal")); len(got) == 0 || got[0] != 1 {
		t.Errorf("terminal = %v", got)
	}
	if got := switchSearch(items, Text("zzz")); len(got) != 0 {
		t.Errorf("zzz = %v", got)
	}

	// Equal scores keep the incoming order (stable sort).
	tied := []switchItem{switchMakeItem("Notes", "Notes"), switchMakeItem("Notes", "Notes")}
	if got := switchSearch(tied, Text("notes")); len(got) != 2 || got[0] != 0 || got[1] != 1 {
		t.Errorf("tied = %v", got)
	}

	// The result list is capped at upstream's limit.
	many := make([]switchItem, 250)
	for i := range many {
		many[i] = switchMakeItem("Window", "App")
	}
	if got := switchSearch(many, Text("")); len(got) != switchMaxResults {
		t.Errorf("many = %d results, want %d", len(got), switchMaxResults)
	}
}
