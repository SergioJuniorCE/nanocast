package main

import (
	"os"
	"path/filepath"
	"slices"
	"testing"
)

func actionIDs(acts []action) []string {
	out := make([]string, len(acts))
	for i, a := range acts {
		out[i] = a.id
	}
	return out
}

func TestBuiltInRowActionMenus(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	l.copyText = func(string) {}

	// Clipboard: Paste, Copy, Pin/Unpin and Delete entry.
	c := clipStateFor(l)
	c.ensureLoaded()
	c.store.add("clip action", 1)
	rows := c.items(l, "")
	if len(rows) != 1 || !slices.Equal(actionIDs(rows[0].actions), []string{"paste", "copy", "toggle-pin", "delete-entry"}) {
		t.Errorf("clipboard actions = %v", actionIDs(rows[0].actions))
	}

	// Emoji: Paste and Copy.
	l.emojiOpenScreen()
	sc := l.topScreen()
	if rs := l.screenResults(sc, "grinning face"); len(rs) == 0 ||
		!slices.Equal(actionIDs(rs[0].actions), []string{"paste", "copy"}) {
		t.Errorf("emoji actions = %+v", rs)
	}
	l.pop()

	// Files: Open, Open file location, Copy path.
	savedQuery := fileSearchQuery
	defer func() { fileSearchQuery = savedQuery }()
	fileSearchQuery = func(string, string, int) fileQueryResult {
		return fileQueryResult{OK: true, Hits: []fileHit{{Path: `C:\Docs\report.pdf`, Name: "report.pdf", Parent: "~\\Docs"}}}
	}
	l.searchFiles("")
	l.query.Set("report")
	rs := l.filterResults()
	if len(rs) == 0 || !slices.Equal(actionIDs(rs[0].actions), []string{"open", "open-file-location", "copy-path"}) {
		t.Errorf("file actions = %+v", rs)
	}
	l.pop()

	// Calendar meetings: Join meeting and Copy meeting link.
	savedLoad := calendarLoadSource
	defer func() { calendarLoadSource = savedLoad }()
	now := l.now()
	event := calendarTestEventForActions(now)
	calendarLoadSource = func(float64, int) calendarResult {
		return calendarResult{Events: []calendarEvent{event}, HasCalendar: true}
	}
	l.showSchedule()
	rs = l.screenResults(l.topScreen(), "")
	foundCal := false
	for _, r := range rs {
		if len(r.actions) == 2 && r.actions[0].id == "join-meeting" && r.actions[1].id == "copy-meeting-link" {
			foundCal = true
		}
	}
	if !foundCal {
		t.Errorf("calendar actions missing: %+v", rs)
	}
	l.pop()

	// Notes: Open, Copy contents, Delete note.
	dir := notesDir(l)
	if _, ok := noteCreate(dir, "Action Note", "note body"); !ok {
		t.Fatal("create note")
	}
	l.push(notesSearchScreen(l))
	rs = l.screenResults(l.topScreen(), "")
	if len(rs) != 1 || !slices.Equal(actionIDs(rs[0].actions), []string{"open", "copy-contents", "delete-note"}) {
		t.Errorf("note actions = %+v", rs)
	}
	l.pop()

	// Layouts: Delete layout (plus the normal Enter restore row).
	if err := os.WriteFile(filepath.Join(l.configDir, "layouts.ini"), []byte(
		"[Office]\r\n1.app=C:\\Apps\\Code.exe\r\n1.display=\\\\.\\DISPLAY1\r\n1.work=0,0,1920,1040\r\n1.rect=0,0,0.5,1\r\n1.state=normal\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	openLayoutsScreen(l)
	rs = l.screenResults(l.topScreen(), "")
	if len(rs) != 1 || !slices.Equal(actionIDs(rs[0].actions), []string{"delete-layout"}) {
		t.Errorf("layout actions = %+v", rs)
	}
	if err := rs[0].actions[0].run(); err != nil {
		t.Fatal(err)
	}
	if got := layLoad(filepath.Join(l.configDir, "layouts.ini")); len(got) != 0 {
		t.Errorf("layout not deleted: %+v", got)
	}
	if l.commandByID("layout:Office") != nil {
		t.Error("deleted layout command remained registered")
	}
	l.pop()
}

func calendarTestEventForActions(now float64) calendarEvent {
	event := calTestEvent("Call", 14, 9, 0, 10, 0, true, "Work")
	event.Start = now + 300
	event.End = now + 1800
	event.Link = &calendarLink{Provider: calendarProviderZoom, URL: "https://zoom.us/j/123"}
	return event
}

func TestRoomActionsAndDelete(t *testing.T) {
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "rooms.ini"), []byte(
		"[Design]\r\nlayout=auto\r\n1.app=figma.exe\r\n1.appName=Figma\r\n1.frame=0,0,1,1\r\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l := newLauncherWith(dir)
	l.hide = func() {}
	st := windowStateFor(l)
	st.rooms = roomLoadRooms(st.roomsPath)
	rows := roomsScreenItems(l, st, "")
	if len(rows) != 1 || !slices.Equal(actionIDs(rows[0].actions),
		[]string{"enter-room", "next-layout", "remember-arrangement", "choose-windows", "delete-room"}) {
		t.Fatalf("room actions = %+v", rows)
	}
	// The dynamic room command gets the same actions in its Ctrl+K menu.
	l.query.Set("design")
	rs := l.filterResults()
	var roomRow *result
	for i := range rs {
		if rs[i].key == "room:Design" {
			roomRow = &rs[i]
			break
		}
	}
	if roomRow == nil {
		t.Fatalf("room query rows = %+v", titleList(rs))
	}
	if acts := l.actionsFor(*roomRow); !slices.Equal(actionIDs(acts),
		[]string{"enter-room", "next-layout", "remember-arrangement", "choose-windows", "delete-room"}) {
		t.Errorf("root room actions = %v", actionIDs(acts))
	}
	savedConfirm := roomDeleteConfirm
	roomDeleteConfirm = func(string) bool { return true }
	defer func() { roomDeleteConfirm = savedConfirm }()
	if err := rows[0].actions[4].run(); err != nil {
		t.Fatal(err)
	}
	if len(roomLoadRooms(st.roomsPath)) != 0 {
		t.Error("room was not deleted from rooms.ini")
	}
	if l.commandByID("room:Design") != nil {
		t.Error("deleted room command remained registered")
	}
}
