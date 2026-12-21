package main

import (
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func TestCtrlShiftEnterRunsSelectedAppAsAdmin(t *testing.T) {
	l := testLauncher(t)
	var elevated []string
	hidden := 0
	l.hide = func() { hidden++ }
	l.launch = func(mygo.InstalledApp) error { t.Fatal("unexpected normal launch"); return nil }
	l.runAs = func(a mygo.InstalledApp) error { elevated = append(elevated, a.Name); return nil }
	tt := ui.NewTester(l.view, width, height)
	l.apps.Set(installed())
	tt.Frame()
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Type("vsc")
	tt.Frame()
	tt.Key(ui.Ctrl, ui.KeyEnter)
	if len(elevated) != 0 || hidden != 0 {
		t.Fatal("Ctrl+Enter triggered the administrator shortcut")
	}
	tt.Key(ui.Ctrl|ui.Shift, ui.KeyEnter)
	if len(elevated) != 1 || elevated[0] != "Visual Studio Code" || hidden != 1 {
		t.Fatalf("elevated %v, hid %d times", elevated, hidden)
	}

	tt.Key(0, ui.KeyEscape)
	tt.Type("2+2")
	tt.Frame()
	tt.Key(ui.Ctrl|ui.Shift, ui.KeyEnter)
	if len(elevated) != 1 || hidden != 1 {
		t.Fatal("administrator shortcut acted on a calculator result")
	}
}
