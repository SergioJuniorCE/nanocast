package main

import (
	"github.com/egoist/mygo"
)

func init() {
	registerFeature(feature{
		name:     "raycast",
		commands: raycastCommands,
	})
}

func raycastCommands(l *launcher) []command {
	return []command{
		{
			id:       "nanocast:raycast-import",
			title:    "Import from Raycast",
			keywords: "raycast import rayconfig migrate",
			keepOpen: true,
			run: func() error {
				go rayPickImportFile(l)
				return nil
			},
		},
	}
}

func rayPickImportFile(l *launcher) {
	paths, err := mygo.Dialog.Open(mygo.OpenDialogOptions{
		Parent:  l.panel,
		Title:   "Import from Raycast",
		Filters: []mygo.FileFilter{{Name: "Raycast export", Extensions: []string{"rayconfig"}}, {Name: "All files", Extensions: []string{"*"}}},
	})
	if err != nil || len(paths) == 0 {
		if err != nil {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "NanoCast", Message: err.Error()})
		}
		return
	}
	raw, ok := bkReadFile(paths[0], 600<<20)
	if !ok {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "NanoCast", Message: rayErrorText(rayErrCorrupt)})
		return
	}
	if !rayIsExport(raw) {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "NanoCast", Message: rayErrorText(rayErrNotRaycastFile)})
		return
	}
	push := func() {
		l.push(&screen{
			title:       "Import from Raycast",
			placeholder: "Passphrase for this Raycast export…",
			password:    true,
			items: func(q string) []result {
				return []result{{
					key:      "raycast:import",
					kind:     kindItem,
					title:    "Decrypt and import",
					right:    "Raycast",
					action:   "Import",
					keepOpen: true,
					run: func() error {
						pass := l.query.Peek()
						l.pop()
						l.hide()
						go func() {
							var summary raySummary
							errText := rayImportBytes(l.configDir, raw, pass, l.now(), &summary)
							if errText != "" {
								_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "NanoCast", Message: errText})
								return
							}
							mygo.RunOnMain(l.reloadImportedData)
							_, _ = mygo.Dialog.Message(mygo.MessageOptions{
								Type:    mygo.MessageInfo,
								Title:   "NanoCast",
								Message: raySummaryText(&summary),
							})
						}()
						return nil
					},
				}}
			},
		})
	}
	if l.panel != nil {
		l.panel.Update(push)
	}
}
