package main

import (
	"fmt"
	"strings"
	"time"

	"github.com/egoist/mygo"
)

func init() {
	registerFeature(feature{
		name:     "backup",
		commands: bakcupCommands,
	})
}

func bakcupCommands(l *launcher) []command {
	return []command{
		{
			id:       "nanocast:export-backup",
			title:    "Export Backup",
			keywords: "backup export save tinycast nanocast",
			run: func() error {
				go runExportBackup(l)
				return nil
			},
		},
		{
			id:       "nanocast:restore-backup",
			title:    "Restore Backup",
			keywords: "backup restore import tinycast nanocast",
			run: func() error {
				go runRestoreBackup(l)
				return nil
			},
		},
	}
}

func bkBackupFileName() string {
	return "NanoCast-" + time.Now().Format("2006-01-02") + ".nanocast"
}

func runExportBackup(l *launcher) {
	path, err := mygo.Dialog.Save(mygo.SaveDialogOptions{
		Parent:      l.panel,
		Title:       "Export Backup",
		DefaultPath: bkBackupFileName(),
		Filters:     []mygo.FileFilter{{Name: "NanoCast Backup", Extensions: []string{"nanocast", "tinycast"}}},
	})
	if err != nil || path == "" {
		if err != nil {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "Export Failed", Message: err.Error()})
		}
		return
	}
	var summary bkExportSummary
	var errText string
	if !bkExportToFile(l.configDir, path, l.now(), &summary, &errText) {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "Export Failed", Message: errText})
		return
	}
	_, _ = mygo.Dialog.Message(mygo.MessageOptions{
		Type:    mygo.MessageInfo,
		Title:   "Backup Exported",
		Message: bkExportSummaryText(&summary),
	})
}

func bkRestorePrompt(manifest *bkManifest, configDir string) string {
	var b strings.Builder
	b.WriteString("Restoring this backup will:\n\n")
	if manifest.has("configuration") {
		b.WriteString("• Replace settings, hotkeys, aliases and favorites.\n")
	}
	if manifest.has("quicklinks") {
		fmt.Fprintf(&b, "• Replace quicklinks (%d).\n", manifest.count("quicklinks"))
	}
	if manifest.has("customCommands") {
		fmt.Fprintf(&b, "• Replace custom commands (%d). Custom commands can run arbitrary programs.\n", manifest.count("customCommands"))
	}
	if manifest.has("clipboard") {
		fmt.Fprintf(&b, "• Merge clipboard history (%d clips).\n", manifest.count("clipboard"))
	}
	if manifest.has("snippets") {
		fmt.Fprintf(&b, "• Merge snippets (%d).\n", manifest.count("snippets"))
	}
	if manifest.has("notes") {
		fmt.Fprintf(&b, "• Merge notes (%d).\n", manifest.count("notes"))
	}
	if manifest.has("learning") {
		fmt.Fprintf(&b, "• Replace launcher ranking (%d records).\n", manifest.count("learning"))
	}
	if manifest.has("windowManagement") && manifest.count("windowManagement") > 0 {
		b.WriteString("• Window layouts, rooms and sizes aren't supported on Windows and will be skipped.\n")
	}
	fmt.Fprintf(&b, "\nYour current files will first be copied to %s\\backups\\<timestamp>\\.\n\nContinue?", configDir)
	return b.String()
}

func runRestoreBackup(l *launcher) {
	paths, err := mygo.Dialog.Open(mygo.OpenDialogOptions{
		Parent:  l.panel,
		Title:   "Restore Backup",
		Filters: []mygo.FileFilter{{Name: "NanoCast Backup", Extensions: []string{"nanocast", "tinycast"}}},
	})
	if err != nil || len(paths) == 0 {
		if err != nil {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "Restore Failed", Message: err.Error()})
		}
		return
	}
	var prepared bkPreparedRestore
	var errText string
	if !bkPrepareRestoreFile(paths[0], &prepared, &errText) {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "Restore Failed", Message: errText})
		return
	}
	res, err := mygo.Dialog.Message(mygo.MessageOptions{
		Type:          mygo.MessageWarning,
		Title:         "Restore Backup",
		Message:       bkRestorePrompt(&prepared.manifest, l.configDir),
		Buttons:       []string{"Yes", "No"},
		DefaultButton: 1,
		CancelButton:  1,
	})
	if err != nil || res.Button != 0 {
		return
	}
	var summary bkImportSummary
	var backupDir string
	if !bkApplyRestoreDisk(l.configDir, &prepared, &summary, l.now(), &backupDir, &errText) {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "Restore Failed", Message: errText})
		return
	}
	l.reloadImportedData()
	text := bkRestoreSummaryText(&summary)
	if backupDir != "" {
		text += "\n\nPrevious files were copied to:\n" + backupDir
	}
	_, _ = mygo.Dialog.Message(mygo.MessageOptions{
		Type:    mygo.MessageInfo,
		Title:   "Backup Restored",
		Message: text,
	})
}

// reloadImportedData picks up files a restore, Raycast import or sync merge
// rewrote, as C++ did: settings, frecency ranking and clipboard history.
// Snippets are read each time their screen opens.
func (l *launcher) reloadImportedData() {
	l.reloadSettings()
	l.rebuildCommands()
	if l.rankPath != "" {
		l.table = LoadRanking(l.rankPath, l.now())
	}
	if v, ok := clipStates.Load(l); ok {
		c := v.(*clipFeature)
		c.store = clipLoad(c.path, c.dir)
		c.store.dir = c.dir
		c.loadOnce.Do(func() {}) // the fresh store counts as loaded
		c.changed()
	}
	l.rankTick.Update(func(v int) int { return v + 1 })
}
