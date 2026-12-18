package main

import (
	"log"
	"os"
	"slices"
	"sort"
	"strconv"
	"strings"
	"time"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

type roomPickerPick struct {
	IsApp   bool
	Live    roomLiveWindow
	App     string
	AppID   string
	AppName string
}

type roomPickRow struct {
	IsApp      bool
	Live       roomLiveWindow
	App        string
	AppID      string
	AppName    string
	Picked     bool
	PickNumber int
}

type roomPickerState struct {
	editing string
	name    string
	picks   []roomPickerPick
	loaded  bool
	windows []roomLiveWindow
}

func init() {
	registerFeature(feature{
		name:     "rooms",
		commands: roomCommands,
		start:    roomsStart,
	})
}

func roomCommands(l *launcher) []command {
	st := windowStateFor(l)
	st.rooms = roomLoadRooms(st.roomsPath)
	out := []command{
		{
			id: "nanocast:switch-room", title: "Switch Room", keepOpen: true,
			run: func() error { openRoomsScreen(l); return nil },
		},
		{
			id: "nanocast:create-room", title: "Create Room", keepOpen: true,
			run: func() error { openRoomsScreen(l); return nil },
		},
		{
			id: "nanocast:previous-room", title: "Switch to Previous Room",
			run: func() error { enterPreviousRoom(l); return nil },
		},
		{
			id: "nanocast:tidy-current-room", title: "Tidy Current Room",
			run: func() error { tidyCurrentRoom(l); return nil },
		},
	}
	// Saved rooms are addressable by their C++ command ID (room:<name>) for
	// root search, hotkeys, deeplinks, aliases and favorites.
	for _, roomVal := range st.rooms {
		name := roomVal.Name
		out = append(out, command{
			id: roomID(name), title: name, keywords: "room windows",
			actions: roomMenuActions(l, st, name, func() {
				state := windowStateFor(l)
				state.rooms = roomLoadRooms(state.roomsPath)
			}),
			run: func() error {
				state := windowStateFor(l)
				rooms := roomLoadRooms(state.roomsPath)
				state.rooms = rooms
				if i := roomFindByName(rooms, name); i >= 0 {
					l.hide()
					enterRoomAt(l, state, i)
				}
				return nil
			},
		})
	}
	return out
}

func roomsStart(l *launcher) {
	st := windowStateFor(l)
	st.reloadSettings()
	if _, err := os.Stat(st.roomsPath); err != nil {
		_ = roomSaveRooms(nil, st.roomsPath)
	}
	st.rooms = roomLoadRooms(st.roomsPath)
	if st.currentRoom != "" && roomFindByName(st.rooms, st.currentRoom) < 0 {
		st.currentRoom = ""
	}
	st.minimums = roomLoadMinStore(st.minimumsPath)
	st.ledger = roomLoadLedger(st.ledgerPath)
	if len(st.ledger.Entries) > 0 {
		roomRestoreLedger(&st.ledger, st.ledgerPath)
	}
	mygo.App.OnWillQuit(func(e *mygo.QuitEvent) {
		if len(st.ledger.Entries) > 0 {
			roomRestoreLedger(&st.ledger, st.ledgerPath)
		}
	})
}

func roomTargetDisplay() (roomDisplay, bool) {
	if d, ok := roomCursorDisplay(); ok {
		return d, true
	}
	displays := roomConnectedDisplays()
	if len(displays) == 0 {
		return roomDisplay{}, false
	}
	return displays[0], true
}

func roomValidationMessage(validation roomValidation) string {
	switch validation {
	case roomValidationEmptyName:
		return "Enter a name for the room."
	case roomValidationDuplicateName:
		return "A room with this name already exists."
	case roomValidationNoWindows:
		return "Choose at least one window for the room."
	case roomValidationInvalidCharacter:
		return "Names cannot contain null characters."
	default:
		return ""
	}
}

func cloneRoom(r room) room {
	out := r
	out.Windows = make([]roomWindow, len(r.Windows))
	copy(out.Windows, r.Windows)
	for i := range out.Windows {
		if r.Windows[i].Cell != nil {
			c := *r.Windows[i].Cell
			out.Windows[i].Cell = &c
		}
	}
	out.LayoutsByDisplay = make(map[string]roomKind, len(r.LayoutsByDisplay))
	for k, v := range r.LayoutsByDisplay {
		out.LayoutsByDisplay[k] = v
	}
	return out
}

func openRoomsScreen(l *launcher) {
	st := windowStateFor(l)
	st.reloadSettings()
	st.rooms = roomLoadRooms(st.roomsPath)
	if st.currentRoom != "" && roomFindByName(st.rooms, st.currentRoom) < 0 {
		st.currentRoom = ""
	}
	tick := ui.NewSignal(0)
	refresh := func() {
		tick.Update(func(v int) int { return v + 1 })
	}
	sc := &screen{
		title:       "Switch Room",
		placeholder: "Search rooms…",
		tick:        tick,
		items: func(q string) []result {
			return roomsScreenItemsRefresh(l, st, q, refresh)
		},
		keys: func(mods ui.Modifiers, key ui.Key) bool {
			if key != ui.KeyTab {
				return false
			}
			rs := l.results.Peek()
			i := selectableIndex(rs, l.chosen.Peek())
			if i >= 0 && strings.HasPrefix(rs[i].key, "room:") {
				if idx := roomFindByID(st.rooms, rs[i].key); idx >= 0 {
					cycleRoomLayout(l, st, idx, mods&ui.Shift != 0)
					refresh()
				}
			}
			return true
		},
	}
	l.push(sc)
}

var roomDeleteConfirm = func(name string) bool {
	res, err := mygo.Dialog.Message(mygo.MessageOptions{
		Type:          mygo.MessageWarning,
		Title:         "NanoCast",
		Message:       "Delete \"" + name + "\"?\n\nIts windows stay open. Its shortcut goes with it.",
		Buttons:       []string{"OK", "Cancel"},
		DefaultButton: 0,
		CancelButton:  1,
	})
	return err == nil && res.Button == 0
}

func rememberRoomArrangement(l *launcher, st *windowState, index int) {
	if index < 0 || index >= len(st.rooms) {
		return
	}
	roomVal := st.rooms[index]
	live := roomSnapshotWindows()
	assignment := roomMatchWindows(roomVal.Windows, live, roomClaimedHwnds(st.rooms, roomVal.Name))
	var arranged []roomLiveWindow
	var kept []roomWindow
	for i := range roomVal.Windows {
		found := assignment[i]
		if found >= 0 && found < len(live) && !live[found].Minimized {
			arranged = append(arranged, live[found])
		} else {
			kept = append(kept, roomVal.Windows[i])
		}
	}
	if len(arranged) == 0 {
		log.Printf("None of %s's windows are open", roomVal.Name)
		return
	}
	displays := roomConnectedDisplays()
	counts := map[string]int{}
	for _, window := range arranged {
		display := roomDisplayForRect(window.Frame, displays)
		if display >= 0 {
			counts[displays[display].Device]++
		}
	}
	var host roomDisplay
	haveHost := false
	bestCount := -1
	devices := make([]string, 0, len(counts))
	for device := range counts {
		devices = append(devices, device)
	}
	sort.Strings(devices)
	for _, device := range devices {
		count := counts[device]
		if count <= bestCount {
			continue
		}
		for _, display := range displays {
			if display.Device == device {
				host = display
				haveHost = true
				bestCount = count
			}
		}
	}
	if !haveHost {
		if target, ok := roomTargetDisplay(); ok {
			host = target
			haveHost = true
		}
	}
	if !haveHost {
		return
	}
	minimums := make([]roomSize, 0, len(arranged))
	for _, window := range arranged {
		minimums = append(minimums, st.minimums.sizeFor(roomWindowKey(window.App, window.AppID, window.AppName)))
	}
	learned, reading := roomLearnRoom(roomVal, arranged, kept, host, len(counts) > 1, float64(st.windowGap), minimums, false)
	validation := roomValidateRoom(st.rooms, &learned, roomVal.Name)
	if validation != roomValidationOk {
		log.Print(roomValidationMessage(validation))
		return
	}
	st.rooms[index] = learned
	if !roomSaveRooms(st.rooms, st.roomsPath) {
		log.Print("Could not write rooms.ini.")
		return
	}
	log.Printf("%s \u2014 remembered as %s", roomVal.Name, roomKindTitle(reading.Kind))
}

func deleteRoomAt(l *launcher, st *windowState, index int) bool {
	if index < 0 || index >= len(st.rooms) {
		return false
	}
	name := st.rooms[index].Name
	if !roomDeleteConfirm(name) {
		return false
	}
	if strings.EqualFold(st.currentRoom, name) {
		st.currentRoom = ""
	}
	st.rooms = append(st.rooms[:index], st.rooms[index+1:]...)
	if !roomSaveRooms(st.rooms, st.roomsPath) {
		log.Print("Could not write rooms.ini.")
		return false
	}
	l.rebuildCommands()
	return true
}

func roomMenuActions(l *launcher, st *windowState, name string, refresh func()) []action {
	return []action{
		{id: "enter-room", label: "Enter room", icon: actionOpenIcon, keys: "↵", group: 0, run: func() error {
			idx := roomFindByName(st.rooms, name)
			if idx >= 0 {
				l.hide()
				enterRoomAt(l, st, idx)
			}
			return nil
		}},
		{id: "next-layout", label: "Next layout", icon: actionOpenIcon, group: 2, run: func() error {
			if idx := roomFindByName(st.rooms, name); idx >= 0 {
				cycleRoomLayout(l, st, idx, false)
				if refresh != nil {
					refresh()
				}
			}
			return nil
		}},
		{id: "remember-arrangement", label: "Remember arrangement", icon: actionOpenIcon, group: 2, run: func() error {
			if idx := roomFindByName(st.rooms, name); idx >= 0 {
				rememberRoomArrangement(l, st, idx)
				if refresh != nil {
					refresh()
				}
			}
			return nil
		}},
		{id: "choose-windows", label: "Choose windows", icon: actionOpenIcon, group: 2, run: func() error {
			if idx := roomFindByName(st.rooms, name); idx >= 0 {
				openRoomPicker(l, st, name, st.rooms[idx].Name)
			}
			return nil
		}},
		{id: "delete-room", label: "Delete room", icon: actionTrashIcon, group: 3, run: func() error {
			if idx := roomFindByName(st.rooms, name); idx >= 0 {
				if deleteRoomAt(l, st, idx) && refresh != nil {
					refresh()
				}
			}
			return nil
		}},
	}
}

func roomsScreenItems(l *launcher, st *windowState, q string) []result {
	return roomsScreenItemsRefresh(l, st, q, nil)
}

func roomsScreenItemsRefresh(l *launcher, st *windowState, q string, refresh func()) []result {
	trimmed := layTrim(q)
	found := roomSearch(st.rooms, trimmed)
	out := make([]result, 0, len(found)+1)
	var device string
	if target, ok := roomTargetDisplay(); ok {
		device = target.Device
	}
	for _, i := range found {
		roomVal := st.rooms[i]
		index := i
		right := ""
		if st.currentRoom != "" && strings.EqualFold(st.currentRoom, roomVal.Name) {
			right = "Current \u00B7 "
		}
		right += roomSummary(roomVal) + " \u00B7 " + roomKindTitle(roomVal.layoutOn(device))
		out = append(out, result{
			key:    roomID(roomVal.Name),
			kind:   kindItem,
			title:  roomVal.Name,
			right:  right,
			action: "Enter Room",
			record: true,
			run: func() error {
				enterRoomAt(l, st, index)
				return nil
			},
			actions: roomMenuActions(l, st, roomVal.Name, refresh),
		})
	}
	if trimmed != "" {
		if existing := roomFindByName(st.rooms, trimmed); existing >= 0 {
			name := st.rooms[existing].Name
			out = append(out, result{
				key:      "room-edit:" + name,
				kind:     kindItem,
				title:    "Choose Windows for \u201C" + name + "\u201D",
				right:    "Pick the open windows that belong in it",
				action:   "Edit Room",
				keepOpen: true,
				run: func() error {
					openRoomPicker(l, st, name, name)
					return nil
				},
			})
		} else {
			name := trimmed
			out = append(out, result{
				key:      "room-create:" + name,
				kind:     kindItem,
				title:    "Create Room \u201C" + name + "\u201D",
				right:    "Pick the open windows that belong in it",
				action:   "Create Room",
				keepOpen: true,
				run: func() error {
					openRoomPicker(l, st, "", name)
					return nil
				},
			})
		}
	}
	return out
}

func sameRoomPick(lhs, rhs roomPickerPick) bool {
	if lhs.IsApp != rhs.IsApp {
		return false
	}
	if !lhs.IsApp {
		return lhs.Live.Hwnd != 0 && lhs.Live.Hwnd == rhs.Live.Hwnd
	}
	return roomAppKey(lhs.App, lhs.AppID, lhs.AppName) == roomAppKey(rhs.App, rhs.AppID, rhs.AppName)
}

func samePickAsRow(pick roomPickerPick, row roomPickRow) bool {
	if pick.IsApp != row.IsApp {
		return false
	}
	if !pick.IsApp {
		return pick.Live.Hwnd != 0 && pick.Live.Hwnd == row.Live.Hwnd
	}
	return roomAppKey(pick.App, pick.AppID, pick.AppName) == roomAppKey(row.App, row.AppID, row.AppName)
}

func openRoomPicker(l *launcher, st *windowState, editing, name string) {
	st.picker = roomPickerState{editing: editing, name: layTrim(name)}
	tick := ui.NewSignal(0)
	refresh := func() {
		tick.Update(func(v int) int { return v + 1 })
	}
	l.push(&screen{
		title:       "Choose Windows",
		placeholder: "Choose windows for room…",
		tick:        tick,
		keys: func(mods ui.Modifiers, key ui.Key) bool {
			if mods&ui.Cmd != 0 && key == ui.KeyEnter {
				saveRoomPicker(l, st)
				return true
			}
			return false
		},
		onClose: func() {
			st.picker = roomPickerState{}
		},
		items: func(q string) []result {
			return roomPickItems(l, st, q, refresh)
		},
	})
}

func loadRoomPickerSnapshot(st *windowState) {
	st.picker.windows = roomSnapshotWindows()
	st.picker.picks = nil
	st.picker.loaded = true
	if st.picker.editing == "" {
		return
	}
	roomIndex := roomFindByName(st.rooms, st.picker.editing)
	if roomIndex < 0 {
		return
	}
	roomVal := st.rooms[roomIndex]
	assignment := roomMatchWindows(roomVal.Windows, st.picker.windows, roomClaimedHwnds(st.rooms, roomVal.Name))
	for i := range roomVal.Windows {
		member := roomVal.Windows[i]
		var pick roomPickerPick
		if assignment[i] >= 0 {
			pick.IsApp = false
			pick.Live = st.picker.windows[assignment[i]]
			pick.App = pick.Live.App
			pick.AppID = pick.Live.AppID
			pick.AppName = pick.Live.AppName
		} else {
			pick.IsApp = true
			pick.App = member.App
			pick.AppID = member.AppID
			pick.AppName = member.AppName
		}
		duplicate := false
		for _, existing := range st.picker.picks {
			if sameRoomPick(existing, pick) {
				duplicate = true
			}
		}
		if !duplicate {
			st.picker.picks = append(st.picker.picks, pick)
		}
	}
}

func roomPickItems(l *launcher, st *windowState, q string, refresh func()) []result {
	p := &st.picker
	if !p.loaded {
		loadRoomPickerSnapshot(st)
	}
	trimmed := layTrim(q)
	folded := layFolded(trimmed)
	matches := func(text string) bool {
		return trimmed == "" || strings.Contains(layFolded(text), folded)
	}
	markPicked := func(row *roomPickRow) {
		for i, pick := range p.picks {
			if samePickAsRow(pick, *row) {
				row.Picked = true
				row.PickNumber = i + 1
				break
			}
		}
	}
	var rows []roomPickRow
	for _, window := range p.windows {
		if trimmed != "" && !matches(window.Title) && !matches(window.AppName) {
			continue
		}
		row := roomPickRow{Live: window, App: window.App, AppID: window.AppID, AppName: window.AppName}
		markPicked(&row)
		rows = append(rows, row)
	}
	addAppRow := func(app, appId, appName string) bool {
		if !matches(appName) {
			return false
		}
		row := roomPickRow{IsApp: true, App: app, AppID: appId, AppName: appName}
		for _, existing := range rows {
			if !existing.IsApp {
				continue
			}
			if roomAppKey(existing.App, existing.AppID, existing.AppName) == roomAppKey(app, appId, appName) {
				return false
			}
		}
		markPicked(&row)
		rows = append(rows, row)
		return true
	}
	if trimmed == "" {
		for _, pick := range p.picks {
			if pick.IsApp {
				addAppRow(pick.App, pick.AppID, pick.AppName)
			}
		}
	} else {
		for _, pick := range p.picks {
			if pick.IsApp {
				addAppRow(pick.App, pick.AppID, pick.AppName)
			}
		}
		added := 0
		for _, app := range l.apps.Peek() {
			if added >= 30 {
				break
			}
			if !matches(app.Name) {
				continue
			}
			open := false
			for _, window := range p.windows {
				if window.AppID == app.ID || strings.EqualFold(window.AppName, app.Name) {
					open = true
					break
				}
			}
			if open {
				continue
			}
			if addAppRow("", app.ID, app.Name) {
				added++
			}
		}
	}
	out := make([]result, 0, len(rows)+1)
	if len(p.picks) > 0 {
		out = append(out, result{
			key:      "roomsave",
			kind:     kindItem,
			title:    "Save Room",
			right:    strconv.Itoa(len(p.picks)) + " selected",
			action:   "Save Room",
			keepOpen: true,
			run: func() error {
				saveRoomPicker(l, st)
				return nil
			},
		})
	}
	for i := range rows {
		row := rows[i]
		title := row.AppName
		detail := row.AppName
		if row.IsApp {
			detail = "App"
		} else if row.Live.Title != "" {
			title = row.Live.Title
		}
		if row.Picked {
			numbered := "#" + strconv.Itoa(row.PickNumber)
			if detail != "" {
				detail = numbered + " \u00B7 " + detail
			} else {
				detail = numbered
			}
		}
		action := "Add"
		if row.Picked {
			action = "Remove"
		}
		key := "roompick:app:" + roomAppKey(row.App, row.AppID, row.AppName)
		if !row.IsApp {
			key = "roompick:win:" + strconv.FormatUint(row.Live.Hwnd, 10)
		}
		out = append(out, result{
			key:      key,
			kind:     kindItem,
			title:    title,
			right:    detail,
			action:   action,
			keepOpen: true,
			run: func() error {
				toggleRoomPick(st, row)
				refresh()
				return nil
			},
		})
	}
	return out
}

func toggleRoomPick(st *windowState, row roomPickRow) {
	found := -1
	for i := range st.picker.picks {
		if samePickAsRow(st.picker.picks[i], row) {
			found = i
			break
		}
	}
	if found >= 0 {
		st.picker.picks = append(st.picker.picks[:found], st.picker.picks[found+1:]...)
		return
	}
	st.picker.picks = append(st.picker.picks, roomPickerPick{
		IsApp: row.IsApp, Live: row.Live, App: row.App, AppID: row.AppID, AppName: row.AppName,
	})
}

func saveRoomPicker(l *launcher, st *windowState) {
	p := &st.picker
	if len(p.picks) == 0 {
		log.Print("Pick at least one window or app for the room")
		return
	}
	name := layTrim(p.name)
	if name == "" {
		log.Print("Type a name for the room first")
		return
	}
	editingIndex := -1
	if p.editing != "" {
		editingIndex = roomFindByName(st.rooms, p.editing)
	}
	var base room
	if editingIndex >= 0 {
		base = cloneRoom(st.rooms[editingIndex])
	}
	base.Name = name
	var livePicked []roomLiveWindow
	for _, pick := range p.picks {
		if !pick.IsApp {
			livePicked = append(livePicked, pick.Live)
		}
	}
	roomVal := base
	if len(livePicked) > 0 {
		displays := roomConnectedDisplays()
		counts := map[string]int{}
		for _, window := range livePicked {
			display := roomDisplayForRect(window.Frame, displays)
			if display >= 0 {
				counts[displays[display].Device]++
			}
		}
		var host roomDisplay
		haveHost := false
		bestCount := -1
		devices := make([]string, 0, len(counts))
		for device := range counts {
			devices = append(devices, device)
		}
		sort.Strings(devices)
		for _, device := range devices {
			count := counts[device]
			if count <= bestCount {
				continue
			}
			for _, display := range displays {
				if display.Device == device {
					host = display
					haveHost = true
					bestCount = count
				}
			}
		}
		if !haveHost {
			if target, ok := roomTargetDisplay(); ok {
				host = target
				haveHost = true
			}
		}
		if haveHost {
			minimums := make([]roomSize, 0, len(livePicked))
			for _, window := range livePicked {
				minimums = append(minimums, st.minimums.sizeFor(roomWindowKey(window.App, window.AppID, window.AppName)))
			}
			learned, _ := roomLearnRoom(base, livePicked, nil, host, len(counts) > 1, float64(st.windowGap), minimums, true)
			learnedWindows := learned.Windows
			roomVal = learned
			roomVal.Windows = nil
			next := 0
			for _, pick := range p.picks {
				if !pick.IsApp {
					if next < len(learnedWindows) {
						roomVal.Windows = append(roomVal.Windows, learnedWindows[next])
						next++
					}
				} else {
					roomVal.Windows = append(roomVal.Windows, roomWindow{
						App: pick.App, AppID: pick.AppID, AppName: pick.AppName, UnitFrame: roomDefaultUnitFrame(),
					})
				}
			}
		} else {
			roomVal.Windows = nil
			for _, pick := range p.picks {
				w := roomWindow{App: pick.App, AppID: pick.AppID, AppName: pick.AppName, UnitFrame: roomDefaultUnitFrame()}
				if !pick.IsApp {
					w.Title = pick.Live.Title
					w.Hwnd = pick.Live.Hwnd
				}
				roomVal.Windows = append(roomVal.Windows, w)
			}
		}
	} else {
		roomVal.Windows = nil
		for _, pick := range p.picks {
			roomVal.Windows = append(roomVal.Windows, roomWindow{
				App: pick.App, AppID: pick.AppID, AppName: pick.AppName, UnitFrame: roomDefaultUnitFrame(),
			})
		}
	}
	roomVal.Name = layTrim(name)
	validation := roomValidateRoom(st.rooms, &roomVal, p.editing)
	if validation != roomValidationOk {
		log.Print(roomValidationMessage(validation))
		return
	}
	savedName := roomVal.Name
	if editingIndex >= 0 {
		st.rooms[editingIndex] = roomVal
	} else {
		st.rooms = append(st.rooms, roomVal)
	}
	slices.SortStableFunc(st.rooms, func(a, b room) int {
		return strings.Compare(layFolded(a.Name), layFolded(b.Name))
	})
	if !roomSaveRooms(st.rooms, st.roomsPath) {
		log.Print("Could not write rooms.ini.")
		return
	}
	st.picker = roomPickerState{}
	l.rebuildCommands()
	l.hide()
	index := roomFindByName(st.rooms, savedName)
	if index >= 0 {
		enterRoomAt(l, st, index)
	}
}

func enterRoomAt(l *launcher, st *windowState, index int) {
	if index < 0 || index >= len(st.rooms) {
		return
	}
	roomVal := cloneRoom(st.rooms[index])
	st.reloadSettings()
	ctx := roomEnterContext{
		gap:          float64(st.windowGap),
		ledger:       &st.ledger,
		ledgerPath:   st.ledgerPath,
		minimums:     &st.minimums,
		minimumsPath: st.minimumsPath,
		claimed:      roomClaimedHwnds(st.rooms, roomVal.Name),
	}
	target, ok := roomTargetDisplay()
	if !ok {
		return
	}
	ctx.target = target
	outcome := roomEnter(roomVal, &ctx)
	if outcome.placed == 0 {
		log.Printf("Couldn't Enter %q\n\nNone of its windows are open. Open them, then choose them again.", roomVal.Name)
		return
	}
	st.currentRoom = roomVal.Name
	if found := roomFindByName(st.rooms, roomVal.Name); found >= 0 {
		st.rooms[found].LastEntered = time.Now().Unix()
		if !roomSaveRooms(st.rooms, st.roomsPath) {
			log.Print("Could not write rooms.ini.")
		}
	}
	if len(outcome.missing) > 0 {
		log.Printf("%s \u2014 %s not open", roomVal.Name, strings.Join(outcome.missing, ", "))
	}
}

func enterPreviousRoom(l *launcher) {
	st := windowStateFor(l)
	index := roomPrevious(st.rooms, st.currentRoom)
	if index < 0 {
		log.Print("No room to go back to")
		return
	}
	enterRoomAt(l, st, index)
}

func tidyCurrentRoom(l *launcher) {
	st := windowStateFor(l)
	index := -1
	if st.currentRoom != "" {
		index = roomFindByName(st.rooms, st.currentRoom)
	}
	if index < 0 {
		log.Print("Enter a room first")
		return
	}
	enterRoomAt(l, st, index)
}

func cycleRoomLayout(l *launcher, st *windowState, index int, backwards bool) {
	if index < 0 || index >= len(st.rooms) {
		return
	}
	target, ok := roomTargetDisplay()
	if !ok {
		return
	}
	live := roomSnapshotWindows()
	choices := roomLayoutChoices(st.rooms[index], live, target, float64(st.windowGap),
		st.minimums.sizes, roomClaimedHwnds(st.rooms, st.rooms[index].Name))
	next, ok := roomNextLayout(st.rooms[index].layoutOn(target.Device), choices, backwards)
	if !ok {
		log.Print("Only one layout fits these windows here")
		return
	}
	if st.rooms[index].LayoutsByDisplay == nil {
		st.rooms[index].LayoutsByDisplay = map[string]roomKind{}
	}
	st.rooms[index].LayoutsByDisplay[layFolded(target.Device)] = next
	if !roomSaveRooms(st.rooms, st.roomsPath) {
		log.Print("Could not write rooms.ini.")
	}
}
