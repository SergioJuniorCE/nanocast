package main

import (
	"math"
	"strings"
	"testing"
)

func closeEnough(a, b float64) bool { return math.Abs(a-b) < 1e-9 }

func TestSystemConfirmEnabled(t *testing.T) {
	for _, v := range []string{"", "   ", "1", "on"} {
		if !confirmEnabled(v) {
			t.Errorf("confirmEnabled(%q) = false, want true", v)
		}
	}
	for _, v := range []string{"0", "off", " OFF ", "False", "no"} {
		if confirmEnabled(v) {
			t.Errorf("confirmEnabled(%q) = true, want false", v)
		}
	}
}

func TestSystemFlippedTheme(t *testing.T) {
	if flippedTheme(0) != 1 || flippedTheme(1) != 0 || flippedTheme(2) != 0 {
		t.Error("flippedTheme did not flip 1 <-> 0")
	}
}

func TestSystemVolumeGrid(t *testing.T) {
	if !closeEnough(volumeClamped(-1), 0) || !closeEnough(volumeClamped(2), 1) || !closeEnough(volumeClamped(0.4), 0.4) {
		t.Error("volumeClamped")
	}
	cases := []struct {
		level float64
		up    bool
		want  float64
	}{
		{0.5, true, 0.55},
		{0.5, false, 0.45},
		{0.0, false, 0.0},
		{0.0, true, 0.05},
		{1.0, true, 1.0},
		{0.02, true, 0.05},
		{0.52, true, 0.55},
		{0.53, false, 0.5},
	}
	for _, c := range cases {
		if got := volumeStepped(c.level, c.up); !closeEnough(got, c.want) {
			t.Errorf("volumeStepped(%v, %v) = %v, want %v", c.level, c.up, got, c.want)
		}
	}
}

func TestSystemCatalog(t *testing.T) {
	actions := systemActionList
	if len(actions) != 14 {
		t.Fatalf("len(systemActionList) = %d, want 14", len(actions))
	}
	confirms := map[string]bool{
		"nanocast:shut-down":         true,
		"nanocast:restart":           true,
		"nanocast:sign-out":          true,
		"nanocast:empty-recycle-bin": true,
	}
	seenIDs, seenNames := map[string]bool{}, map[string]bool{}
	for _, a := range actions {
		if a.name == "" || a.id == "" || a.run == nil || a.enabled == nil {
			t.Errorf("incomplete action %+v", a)
		}
		if !strings.HasPrefix(a.id, "nanocast:") {
			t.Errorf("id %q is not scoped", a.id)
		}
		if seenIDs[a.id] || seenNames[a.name] {
			t.Errorf("duplicate action %q / %q", a.id, a.name)
		}
		seenIDs[a.id], seenNames[a.name] = true, true
		if a.confirms != confirms[a.id] {
			t.Errorf("%s confirms = %v, want %v", a.id, a.confirms, confirms[a.id])
		}
		if a.confirms && (a.confirmTitle == "" || a.confirmMessage == "") {
			t.Errorf("%s missing confirmation copy", a.id)
		}
		if !a.confirms && (a.confirmTitle != "" || a.confirmMessage != "") {
			t.Errorf("%s has confirmation copy but does not confirm", a.id)
		}
	}
	for _, id := range []string{"nanocast:lock-screen", "nanocast:sleep", "nanocast:hibernate",
		"nanocast:empty-recycle-bin", "nanocast:show-desktop", "nanocast:toggle-mute",
		"nanocast:volume-up", "nanocast:volume-down", "nanocast:toggle-dark-mode",
		"nanocast:open-windows-settings", "nanocast:turn-off-display"} {
		if !seenIDs[id] {
			t.Errorf("missing action %s", id)
		}
	}
	// Confirmations follow [General] confirmSystemCommands.
	shutdown := actions[3]
	if !systemShouldConfirm(shutdown, "") || !systemShouldConfirm(shutdown, "1") {
		t.Error("shutdown should confirm by default")
	}
	if systemShouldConfirm(shutdown, "0") || systemShouldConfirm(shutdown, "off") {
		t.Error("shutdown should skip confirmation when disabled")
	}
	if systemShouldConfirm(actions[0], "1") {
		t.Error("lock screen must never confirm")
	}
}
