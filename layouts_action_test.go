package main

import (
	"path/filepath"
	"testing"
)

func TestLayoutRowActionMenuDeletesLayout(t *testing.T) {
	l := testLauncher(t)
	st := windowStateFor(l)
	layout := layLayout{Name: "Office", Entries: []layEntry{{
		App: "notepad.exe", Work: wlRect{Left: 0, Top: 0, Right: 100, Bottom: 100}, X1: 1, Y1: 1,
	}}}
	if !laySave([]layLayout{layout}, filepath.Join(l.configDir, "layouts.ini")) {
		t.Fatal("could not write layouts.ini")
	}
	l.apps.Set(installed())
	openLayoutsScreen(l)
	rs := l.filterResults()
	if len(rs) != 1 || rs[0].title != "Office" {
		t.Fatalf("layout rows = %+v", rs)
	}
	acts := rs[0].actions
	if len(acts) != 1 || acts[0].label != "Delete layout" || acts[0].group != 3 {
		t.Fatalf("layout actions = %+v", acts)
	}
	if err := acts[0].run(); err != nil {
		t.Fatal(err)
	}
	if got := layLoad(filepath.Join(l.configDir, "layouts.ini")); len(got) != 0 {
		t.Errorf("layouts after delete = %+v", got)
	}
	if got := l.filterResults(); len(got) != 0 {
		t.Errorf("screen rows after delete = %+v", got)
	}
	_ = st
}
