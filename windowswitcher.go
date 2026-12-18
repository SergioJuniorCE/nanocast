package main

import (
	"strconv"
	"strings"
)

func init() {
	registerFeature(feature{
		name:     "windowswitcher",
		commands: windowSwitcherCommands,
	})
}

func windowSwitcherCommands(l *launcher) []command {
	return []command{
		{
			id: "nanocast:window", title: "Switch Windows", keepOpen: true,
			run: func() error { windowSwitcherOpen(l); return nil },
		},
		{
			id: "nanocast:window-close", title: "Close Window", keywords: "switch windows close",
			run: func() error { windowCloseHandle(0); return nil },
		},
		{
			id: "nanocast:window-minimize", title: "Minimize Window", keywords: "switch windows minimize",
			run: func() error { windowMinimizeHandle(0); return nil },
		},
	}
}

func windowSwitcherOpen(l *launcher) {
	snapshot := windowSwitcherSnapshot()
	items := make([]switchItem, len(snapshot))
	for i, w := range snapshot {
		items[i] = switchMakeItem(w.title, w.app)
	}
	l.push(&screen{
		title:       "Switch Windows",
		placeholder: "Search windows…",
		items: func(q string) []result {
			query := Text(strings.TrimSpace(q))
			found := switchSearch(items, query)
			out := make([]result, 0, len(found))
			for _, i := range found {
				out = append(out, windowSwitcherRow(l, snapshot[i]))
			}
			return out
		},
	})
}

func windowSwitcherRow(l *launcher, w windowSwitcherInfo) result {
	hwnd := w.hwnd
	row := result{
		key:      "window:" + strconv.FormatUint(uint64(hwnd), 10),
		kind:     kindItem,
		title:    w.title,
		right:    w.app,
		action:   "Switch to Window",
		keepOpen: true,
		run: func() error {
			windowFocusHandle(hwnd)
			if l.hide != nil {
				l.hide()
			}
			return nil
		},
	}
	row.actions = []action{
		{id: "close-window", label: "Close Window", icon: actionTrashIcon, group: 3, run: func() error {
			windowCloseHandle(hwnd)
			if l.hide != nil {
				l.hide()
			}
			return nil
		}},
		{id: "minimize-window", label: "Minimize Window", group: 2, run: func() error {
			windowMinimizeHandle(hwnd)
			if l.hide != nil {
				l.hide()
			}
			return nil
		}},
	}
	return row
}
