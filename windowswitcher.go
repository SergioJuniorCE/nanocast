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
			run: func() error { windowCloseHandle(l, 0); return nil },
		},
		{
			id: "nanocast:window-minimize", title: "Minimize Window", keywords: "switch windows minimize",
			run: func() error { windowMinimizeHandle(l, 0); return nil },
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
				w := snapshot[i]
				hwnd := w.hwnd
				out = append(out, result{
					key:      "window:" + strconv.FormatUint(uint64(hwnd), 10),
					kind:     kindItem,
					title:    w.title,
					right:    w.app,
					action:   "Switch to Window",
					keepOpen: true,
					run: func() error {
						windowFocusHandle(hwnd)
						l.hide()
						return nil
					},
					actions: []action{
						{id: "close-window", label: "Close window", icon: actionTrashIcon, group: 3, run: func() error {
							windowCloseHandle(l, hwnd)
							l.hide()
							return nil
						}},
						{id: "minimize-window", label: "Minimize", icon: actionOpenIcon, group: 2, run: func() error {
							windowMinimizeHandle(l, hwnd)
							l.hide()
							return nil
						}},
					},
				})
			}
			return out
		},
	})
}
