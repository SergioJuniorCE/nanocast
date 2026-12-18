//go:build !windows

package main

import (
	"github.com/egoist/mygo"
)

func runAsAdmin(app mygo.InstalledApp) error {
	return nil
}

func openFileLocation(app mygo.InstalledApp) error {
	mygo.Shell.ShowItemInFolder(app.Path)
	return nil
}
