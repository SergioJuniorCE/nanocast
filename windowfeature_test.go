package main

import (
	"os"
	"path/filepath"
	"testing"
)

func TestWindowCommandsAndSettings(t *testing.T) {
	dir := t.TempDir()
	settings := "[General]\nwindowGap=24\n[WindowSizes]\nHalf=0,0,50%,100%\nEditor=800,600\n"
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte(settings), 0o644); err != nil {
		t.Fatal(err)
	}
	l := newLauncherWith(dir)
	st := windowStateFor(l)
	if st.windowGap != 24 {
		t.Errorf("windowGap = %d, want 24", st.windowGap)
	}
	if len(st.windowSizes) != 2 || st.windowSizes[0].ID != "windowsize:Half" {
		t.Fatalf("windowSizes = %+v", st.windowSizes)
	}
	for _, id := range []string{
		"nanocast:window-left-half", "nanocast:window-restore", "windowsize:Half",
		"nanocast:window", "nanocast:window-close", "nanocast:window-minimize",
		"nanocast:save-window-layout", "nanocast:restore-layout",
		"nanocast:switch-room", "nanocast:create-room",
		"nanocast:previous-room", "nanocast:tidy-current-room",
	} {
		if l.commandByID(id) == nil {
			t.Errorf("missing command %s", id)
		}
	}
	if c := l.commandByID("windowsize:Half"); c == nil || c.title != "Half" {
		t.Errorf("preset command = %+v", c)
	}
}

func TestRoomsScreenRows(t *testing.T) {
	l := testLauncher(t)
	st := windowStateFor(l)
	st.rooms = []room{{Name: "Design", Windows: []roomWindow{roomWin("figma", "Flows", 0)}}}
	rows := roomsScreenItems(l, st, "")
	if len(rows) != 1 || rows[0].title != "Design" || rows[0].action != "Enter Room" {
		t.Fatalf("empty query rows = %+v", rows)
	}
	rows = roomsScreenItems(l, st, "design")
	if len(rows) != 2 || rows[1].action != "Edit Room" {
		t.Errorf("existing room rows = %+v", rows)
	}
	rows = roomsScreenItems(l, st, "game")
	if len(rows) != 1 || rows[0].action != "Create Room" {
		t.Errorf("new room rows = %+v", rows)
	}
}

func TestWindowRowActionMenu(t *testing.T) {
	l := testLauncher(t)
	hidden := 0
	l.hide = func() { hidden++ }
	row := windowSwitcherRow(l, windowSwitcherInfo{hwnd: 7, title: "Notepad", app: "Notepad"})
	acts := row.actions
	if len(acts) != 2 || acts[0].label != "Close Window" || acts[1].label != "Minimize Window" {
		t.Fatalf("window actions = %v", actionLabels(acts))
	}
	if acts[0].group != 3 || acts[1].group != 2 {
		t.Errorf("window action groups = %d %d, want 3 2", acts[0].group, acts[1].group)
	}
	if err := acts[0].run(); err != nil || hidden != 1 {
		t.Errorf("close window err=%v hidden=%d", err, hidden)
	}
	if err := acts[1].run(); err != nil || hidden != 2 {
		t.Errorf("minimize window err=%v hidden=%d", err, hidden)
	}
}
