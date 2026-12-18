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
