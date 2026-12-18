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

func TestWindowSettingsUseSettingsCache(t *testing.T) {
	dir := t.TempDir()
	writeUTF16Settings(t, dir,
		"[General]\r\nwindowGap=24\r\n[WindowSizes]\r\nHalf=0,0,50%,100%\r\nEditor=800,600\r\n")
	l := newLauncherWith(dir)
	st := windowStateFor(l)
	if st.windowGap != 24 || len(st.windowSizes) != 2 || st.windowSizes[0].ID != "windowsize:Half" {
		t.Fatalf("window state from UTF-16 settings = gap %d sizes %+v", st.windowGap, st.windowSizes)
	}
	if err := setSetting("General", "windowGap", "99"); err != nil {
		t.Fatal(err)
	}
	if err := setSetting("WindowSizes", "Terminal", "960,540"); err != nil {
		t.Fatal(err)
	}
	st.reloadSettings()
	if st.windowGap != 64 {
		t.Errorf("windowGap clamp = %d, want 64", st.windowGap)
	}
	if len(st.windowSizes) != 3 || st.windowSizes[2].ID != "windowsize:Terminal" {
		t.Errorf("reloaded window sizes = %+v", st.windowSizes)
	}
}

func TestSavedLayoutsAndRoomsAreCommands(t *testing.T) {
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "layouts.ini"), []byte(
		"; layouts\r\n[Office]\r\n1.app=C:\\Apps\\Code.exe\r\n1.display=\\\\.\\DISPLAY1\r\n1.work=0,0,1920,1040\r\n1.rect=0,0,0.5,1\r\n1.state=normal\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "rooms.ini"), []byte(
		"; rooms\r\n[Design]\r\nlayout=auto\r\n1.app=figma.exe\r\n1.appName=Figma\r\n1.frame=0,0,1,1\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l := newLauncherWith(dir)
	l.apps.Set(installed())
	for _, id := range []string{"layout:Office", "room:Design"} {
		if l.commandByID(id) == nil {
			t.Errorf("missing dynamic command %s", id)
		}
		found := false
		for _, cmdID := range l.bindingCommandIDs() {
			if cmdID == id {
				found = true
				break
			}
		}
		if !found {
			t.Errorf("binding command IDs missing %s", id)
		}
	}
	l.query.Set("office")
	rs := l.filterResults()
	foundLayout := false
	for _, r := range rs {
		if r.key == "layout:Office" {
			foundLayout = true
		}
	}
	if !foundLayout {
		t.Errorf("search did not find layout command: %v", titleList(rs))
	}
	// Aliases can name the dynamic command IDs too.
	if err := setSetting("Aliases", "desk", "layout:Office"); err != nil {
		t.Fatal(err)
	}
	l.applySettings()
	l.query.Set("desk")
	rs = l.filterResults()
	if len(rs) == 0 || rs[0].key != "layout:Office" {
		t.Errorf("alias query = %+v", titleList(rs))
	}
}
