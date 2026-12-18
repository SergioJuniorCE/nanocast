package main

import (
	"log"
	"os"

	"github.com/egoist/mygo/ui"
)

func init() {
	registerFeature(feature{
		name:     "layouts",
		commands: layoutCommands,
		start:    layoutsStart,
	})
}

func layoutCommands(l *launcher) []command {
	st := windowStateFor(l)
	st.layouts = layLoad(st.layoutsPath)
	out := []command{
		{
			id: "nanocast:save-window-layout", title: "Save Window Layout", keepOpen: true,
			run: func() error { saveWindowLayout(l); return nil },
		},
		{
			id: "nanocast:restore-layout", title: "Restore Layout", keepOpen: true,
			run: func() error { openLayoutsScreen(l); return nil },
		},
	}
	// Saved layouts are addressable by their C++ command ID (layout:<name>)
	// for hotkeys, deeplinks, aliases and favorites.
	for _, layout := range st.layouts {
		name := layout.Name
		out = append(out, command{
			id: layID(name), title: name, keywords: "layout restore windows",
			run: func() error {
				state := windowStateFor(l)
				layouts := layLoad(state.layoutsPath)
				if i := layFindByName(layouts, name); i >= 0 {
					layoutsRunRestore(layouts[i])
				}
				return nil
			},
		})
	}
	return out
}

func layoutsStart(l *launcher) {
	st := windowStateFor(l)
	st.reloadSettings()
	if _, err := os.Stat(st.layoutsPath); err != nil {
		_ = laySave(nil, st.layoutsPath)
	}
	st.layouts = layLoad(st.layoutsPath)
}

func saveWindowLayout(l *launcher) {
	draft := layCaptureLayout("")
	if len(draft.Entries) == 0 {
		log.Print("NanoCast could not find any open windows to save.")
		return
	}
	st := windowStateFor(l)
	st.layoutDraft = draft
	l.push(&screen{
		title:       "Save Window Layout",
		placeholder: "Name this layout…",
		items: func(q string) []result {
			name := layTrim(q)
			if name == "" {
				return nil
			}
			return []result{{
				key:      "layout-new:" + name,
				kind:     kindItem,
				title:    name,
				right:    "Save layout",
				action:   "Save Layout",
				keepOpen: true,
				run: func() error {
					if saveLayoutNamed(l, name) {
						l.hide()
					}
					return nil
				},
			}}
		},
	})
}

func saveLayoutNamed(l *launcher, rawName string) bool {
	name := layTrim(rawName)
	if name == "" {
		return false
	}
	st := windowStateFor(l)
	st.layouts = layLoad(st.layoutsPath)
	if layFindByName(st.layouts, name) >= 0 {
		log.Print("A window layout with this name already exists.")
		return false
	}
	if len(st.layouts) >= layMaxLayouts {
		log.Print("Too many saved window layouts.")
		return false
	}
	st.layoutDraft.Name = name
	updated := append([]layLayout(nil), st.layouts...)
	updated = append(updated, st.layoutDraft)
	laySortLayouts(updated)
	if !laySave(updated, st.layoutsPath) {
		log.Print("Could not write layouts.ini.")
		return false
	}
	st.layouts = updated
	st.layoutDraft = layLayout{}
	l.rebuildCommands()
	return true
}

func deleteLayoutNamed(l *launcher, name string) bool {
	st := windowStateFor(l)
	st.layouts = layLoad(st.layoutsPath)
	index := layFindByName(st.layouts, name)
	if index < 0 {
		return false
	}
	st.layouts = append(st.layouts[:index], st.layouts[index+1:]...)
	if !laySave(st.layouts, st.layoutsPath) {
		log.Print("Could not write layouts.ini.")
		return false
	}
	l.rebuildCommands()
	return true
}

func openLayoutsScreen(l *launcher) {
	st := windowStateFor(l)
	st.layouts = layLoad(st.layoutsPath)
	tick := ui.NewSignal(0)
	l.push(&screen{
		title:       "Restore Layout",
		placeholder: "Search layouts…",
		tick:        tick,
		items: func(q string) []result {
			found := laySearch(st.layouts, layTrim(q))
			out := make([]result, 0, len(found))
			for _, i := range found {
				layout := st.layouts[i]
				name := layout.Name
				out = append(out, result{
					key:    layID(name),
					kind:   kindItem,
					title:  name,
					right:  laySummary(layout),
					action: "Restore Layout",
					run: func() error {
						layoutsRunRestore(layout)
						return nil
					},
					actions: []action{
						{id: "delete-layout", label: "Delete layout", icon: actionTrashIcon, group: 3, run: func() error {
							if deleteLayoutNamed(l, name) {
								tick.Update(func(v int) int { return v + 1 })
							}
							return nil
						}},
					},
				})
			}
			return out
		},
	})
}
