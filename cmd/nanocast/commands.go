package main

import (
	"log"
	"sort"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

// command is a built-in palette entry that is not an installed app.
type command struct {
	id        string
	title     string
	keywords  string // folded aliases the search matches beside the title
	titleText SearchText
	kwText    SearchText
	res       result
	icon      *ui.SVG
	run       func() error
	keepOpen  bool // run without hiding the panel (commands that push a screen)
	actions   []action
}

var (
	searchIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></svg>`))
	powerIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M18.36 6.64a9 9 0 1 1-12.73 0"/><line x1="12" y1="2" x2="12" y2="12"/></svg>`))
	folderIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M4 20h16a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-7.93a2 2 0 0 1-1.66-.9l-.82-1.2A2 2 0 0 0 7.93 3H4a2 2 0 0 0-2 2v13c0 1.1.9 2 2 2Z"/></svg>`))
	calcIcon   = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="16" height="20" x="4" y="2" rx="2"/><line x1="8" x2="16" y1="6" y2="6"/><line x1="16" x2="16" y1="14" y2="18"/><path d="M16 10h.01"/><path d="M12 10h.01"/><path d="M8 10h.01"/><path d="M12 14h.01"/><path d="M8 14h.01"/><path d="M12 18h.01"/><path d="M8 18h.01"/></svg>`))
)

func (l *launcher) buildCommands() []command {
	cmds := []command{
		{
			id: "command:quit", title: "Quit NanoCast", keywords: "exit close quit",
			icon: powerIcon, run: func() error { l.quit(); return nil },
		},
		{
			id: "command:config-folder", title: "Open Config Folder", keywords: "settings config folder data",
			icon: folderIcon,
			run: func() error {
				if err := ensureDir(l.configDir); err != nil {
					log.Print(err)
					return err
				}
				return mygo.Shell.OpenPath(l.configDir)
			},
		},
	}
	cmds = append(cmds, l.featureCommands()...)
	for i := range cmds {
		cmds[i].titleText = Text(cmds[i].title)
		if cmds[i].keywords != "" {
			cmds[i].kwText = Text(cmds[i].keywords)
		}
		cmds[i].res = result{key: cmds[i].id, kind: kindCommand, title: cmds[i].title, right: "Command", actions: cmds[i].actions}
	}
	sort.SliceStable(cmds, func(i, j int) bool {
		return naturalCompare(cmds[i].title, cmds[j].title) < 0
	})
	return cmds
}

func (l *launcher) commandByID(id string) *command {
	for i := range l.commands {
		if l.commands[i].id == id {
			return &l.commands[i]
		}
	}
	return nil
}
